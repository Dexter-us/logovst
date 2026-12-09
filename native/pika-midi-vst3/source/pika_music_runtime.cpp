#include "pika_music_runtime.hpp"

#include "_math_binding.h"
#include "_random_binding.h"
#include "music_binding.h"
#include "pika_binding.h"
#include "pika_frontend.h"
#include "pika_kernel.h"
extern "C" {
#include "pikapython_modules.h"
}

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <cstring>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace PikaMidi {
namespace {

constexpr std::size_t kMaximumSourceBytes = 64 * 1024;
constexpr std::size_t kMaximumMidiEvents = 8192;
constexpr std::uint64_t kInstructionLimit = 1000000;
constexpr std::uint32_t kObjectArenaLimit = 2 * 1024 * 1024;
constexpr double kMinimumCycleBeats = 1.0 / 64.0;
constexpr double kMaximumCycleBeats = 100000.0;
constexpr std::uint32_t kPlanMagic = 0x504D4950;
constexpr std::uint16_t kPlanVersion = 2;
constexpr std::size_t kMaximumTempoChanges = 4096;
constexpr std::size_t kMaximumWaitSegments = 4096;
constexpr std::size_t kMaximumClockSegments = kMaximumWaitSegments + 1;

#pragma pack(push, 1)
struct WirePlanHeader {
  std::uint32_t magic;
  std::uint16_t version;
  std::uint16_t reserved;
  std::uint32_t event_count;
  std::uint32_t tempo_count;
  std::uint32_t clock_segment_count;
  std::uint32_t clock_event_count;
  double cycle_beats;
};

struct WireMidiEvent {
  double beat;
  std::uint8_t status;
  std::uint8_t data1;
  std::uint8_t data2;
  std::uint8_t reserved;
};

struct WireTempoChange {
  double beat;
  double beats_per_minute;
};

struct WireClockSegment {
  double beat_length;
  double wait_seconds;
  std::uint32_t beat_event_count;
  std::uint32_t wait_event_count;
};
#pragma pack(pop)

static_assert(sizeof(WirePlanHeader) == 32);
static_assert(sizeof(WireMidiEvent) == 12);
static_assert(sizeof(WireTempoChange) == 16);
static_assert(sizeof(WireClockSegment) == 24);

struct MusicContext {
  struct WaitMarker {
    double start_beat = 0.0;
    double end_beat = 0.0;
    double seconds = 0.0;
  };

  logo_midi::MusicEngine engine;
  std::vector<WaitMarker> waits;
  std::string callback_error;
};

PikaStatus loadScript(void* opaque, const char* module_name,
                      const char** source, std::size_t* length) {
  if (opaque == nullptr || module_name == nullptr || source == nullptr ||
      length == nullptr) {
    return PIKA_STATUS_MODULE_NOT_FOUND;
  }
  if (std::strcmp(module_name, "__main__") == 0) {
    const auto* text = static_cast<const std::string_view*>(opaque);
    *source = text->data();
    *length = text->size();
    return PIKA_STATUS_OK;
  }
  if (std::strcmp(module_name, "math") != 0 &&
      std::strcmp(module_name, "random") != 0) {
    return PIKA_STATUS_MODULE_NOT_FOUND;
  }
  for (std::size_t index = 0; index < pika_python_frozen_module_count;
       ++index) {
    const auto& module = pika_python_frozen_modules[index];
    if (module.name != nullptr && std::strcmp(module.name, module_name) == 0 &&
        module.format == PIKA_FROZEN_MODULE_SOURCE) {
      *source = reinterpret_cast<const char*>(module.data);
      *length = module.size;
      return PIKA_STATUS_OK;
    }
  }
  return PIKA_STATUS_MODULE_NOT_FOUND;
}

void releaseScript(void*, const char*) {}

const PikaBindingValue& argument(const PikaBindingCall* call,
                                 std::uint8_t index) {
  if (call == nullptr || call->arguments == nullptr ||
      index >= call->argument_count) {
    throw std::invalid_argument("Missing music command argument.");
  }
  return call->arguments[index];
}

double number(const PikaBindingValue& value) {
  if (value.kind == PIKA_BINDING_VALUE_INTEGER) {
    return static_cast<double>(value.as.integer);
  }
  if (value.kind == PIKA_BINDING_VALUE_FLOAT &&
      std::isfinite(value.as.floating)) {
    return value.as.floating;
  }
  throw std::invalid_argument("Music command expects a finite number.");
}

int integer(const PikaBindingValue& value, const char* label) {
  const double numeric = number(value);
  if (numeric < static_cast<double>(INT32_MIN) ||
      numeric > static_cast<double>(INT32_MAX) ||
      std::floor(numeric) != numeric) {
    throw std::invalid_argument(std::string(label) +
                                " must be a whole number.");
  }
  return static_cast<int>(numeric);
}

std::vector<int> pitches(const PikaBindingValue& value) {
  if (value.kind != PIKA_BINDING_VALUE_LIST &&
      value.kind != PIKA_BINDING_VALUE_TUPLE) {
    throw std::invalid_argument("CHORD expects a list or tuple of pitches.");
  }
  if (value.as.sequence.length == 0 ||
      value.as.sequence.length > 64 ||
      value.as.sequence.values == nullptr) {
    throw std::invalid_argument("A chord must contain 1 to 64 pitches.");
  }
  std::vector<int> result;
  result.reserve(value.as.sequence.length);
  for (std::uint32_t i = 0; i < value.as.sequence.length; ++i) {
    result.push_back(integer(value.as.sequence.values[i], "Pitch"));
  }
  return result;
}

void checkEventLimit(MusicContext& context) {
  if (context.engine.events().size() > kMaximumMidiEvents) {
    throw std::length_error("Script generated more than 8,192 MIDI events.");
  }
}

bool isDelayTapMusicFunction(const char* name) {
  static constexpr std::array<const char*, 12> kAllowedFunctions{
      "velocity",       "gate",       "note",      "chord",
      "rest",            "wait",       "steal",     "extend",
      "anticipate",      "ratchet",    "ratchet_spacing",
      "swing"};
  return name != nullptr &&
         std::any_of(kAllowedFunctions.begin(), kAllowedFunctions.end(),
                     [name](const char* allowed) {
                       return std::strcmp(name, allowed) == 0;
                     });
}

void sortClockEvents(std::vector<MidiPlan::ClockEvent>& events) {
  const auto priority = [](const MidiPlan::ClockEvent& event) {
    const auto family = event.event.status & 0xf0;
    return family == 0x80 ||
                   (family == 0x90 && event.event.data2 == 0)
               ? 0
               : 1;
  };
  std::stable_sort(events.begin(), events.end(),
                   [&priority](const auto& left, const auto& right) {
                     if (left.position != right.position) {
                       return left.position < right.position;
                     }
                     return priority(left) < priority(right);
                   });
}

void buildClockSegments(const MusicContext& context, double cycle_beats,
                        MidiPlan& plan) {
  if (context.waits.empty()) {
    return;
  }
  if (context.waits.size() > kMaximumWaitSegments) {
    throw std::length_error("Script contains too many WAIT segments.");
  }

  std::size_t event_index = 0;
  double segment_start_beat = 0.0;
  for (const auto& wait : context.waits) {
    if (!std::isfinite(wait.start_beat) || !std::isfinite(wait.end_beat) ||
        !std::isfinite(wait.seconds) || wait.start_beat < segment_start_beat ||
        wait.end_beat <= wait.start_beat || wait.end_beat > cycle_beats ||
        wait.seconds <= 0.0) {
      throw std::invalid_argument("The WAIT timeline is invalid.");
    }

    MidiPlan::ClockSegment segment;
    segment.beat_length = wait.start_beat - segment_start_beat;
    segment.wait_seconds = wait.seconds;
    while (event_index < context.engine.events().size() &&
           context.engine.events()[event_index].beat < wait.start_beat) {
      const auto& event = context.engine.events()[event_index++];
      if (event.beat < segment_start_beat) {
        throw std::invalid_argument("The WAIT event order is invalid.");
      }
      segment.beat_events.push_back(
          {event.beat - segment_start_beat, event});
    }
    while (event_index < context.engine.events().size() &&
           context.engine.events()[event_index].beat < wait.end_beat) {
      const auto& event = context.engine.events()[event_index++];
      const double fraction =
          (event.beat - wait.start_beat) / (wait.end_beat - wait.start_beat);
      segment.wait_events.push_back({fraction * wait.seconds, event});
    }
    sortClockEvents(segment.beat_events);
    sortClockEvents(segment.wait_events);
    plan.clock_segments.push_back(std::move(segment));
    segment_start_beat = wait.end_beat;
  }

  MidiPlan::ClockSegment final_segment;
  final_segment.beat_length = cycle_beats - segment_start_beat;
  while (event_index < context.engine.events().size()) {
    const auto& event = context.engine.events()[event_index++];
    if (event.beat < segment_start_beat) {
      throw std::invalid_argument("The WAIT event order is invalid.");
    }
    if (event.beat >= cycle_beats) {
      plan.clock_segments.front().beat_events.push_back({0.0, event});
    } else {
      final_segment.beat_events.push_back(
          {event.beat - segment_start_beat, event});
    }
  }
  sortClockEvents(plan.clock_segments.front().beat_events);
  sortClockEvents(final_segment.beat_events);
  plan.clock_segments.push_back(std::move(final_segment));
}

template <typename Callback>
PikaStatus invoke(const PikaBindingCall* call, PikaBindingValue* result,
                  Callback&& callback) noexcept {
  if (call == nullptr || result == nullptr || call->module_context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  auto& context = *static_cast<MusicContext*>(call->module_context);
  context.callback_error.clear();
  try {
    callback(context);
    checkEventLimit(context);
    *result = {};
    result->kind = PIKA_BINDING_VALUE_NONE;
    return PIKA_STATUS_OK;
  } catch (const std::exception& error) {
    context.callback_error = error.what();
  } catch (...) {
    context.callback_error = "Music command failed.";
  }
  return PIKA_STATUS_VALUE_ERROR;
}

}  // namespace
}  // namespace PikaMidi

extern "C" PikaStatus pika_binding_music_tempo(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.set_tempo(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_channel(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.set_channel(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Channel"));
  });
}

extern "C" PikaStatus pika_binding_music_velocity(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.set_velocity(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Velocity"));
  });
}

extern "C" PikaStatus pika_binding_music_gate(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.set_gate(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_note(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.note(PikaMidi::integer(PikaMidi::argument(call, 0), "Pitch"),
                        PikaMidi::number(PikaMidi::argument(call, 1)));
  });
}

extern "C" PikaStatus pika_binding_music_chord(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.chord(PikaMidi::pitches(PikaMidi::argument(call, 0)),
                         PikaMidi::number(PikaMidi::argument(call, 1)));
  });
}

extern "C" PikaStatus pika_binding_music_rest(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.rest(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_wait(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    const double ticks = PikaMidi::number(PikaMidi::argument(call, 0));
    if (ticks > 0.0 &&
        context.waits.size() >= PikaMidi::kMaximumWaitSegments) {
      throw std::length_error("Script contains too many WAIT segments.");
    }
    const double start_beat = context.engine.beat_position();
    context.engine.wait(ticks);
    const double end_beat = context.engine.beat_position();
    if (end_beat > start_beat) {
      context.waits.push_back(
          {start_beat, end_beat, ticks / 60.0});
    }
  });
}

extern "C" PikaStatus pika_binding_music_steal(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.steal(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_extend(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.extend(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_anticipate(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.anticipate(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

extern "C" PikaStatus pika_binding_music_control_change(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.control_change(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Controller"),
        PikaMidi::integer(PikaMidi::argument(call, 1), "Value"));
  });
}

extern "C" PikaStatus pika_binding_music_program_change(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.program_change(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Program"));
  });
}

extern "C" PikaStatus pika_binding_music_pitch_bend(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.pitch_bend(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Pitch bend"));
  });
}

extern "C" PikaStatus pika_binding_music_slide(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.slide(
        PikaMidi::integer(PikaMidi::argument(call, 0), "Start pitch"),
        PikaMidi::integer(PikaMidi::argument(call, 1), "End pitch"),
        PikaMidi::number(PikaMidi::argument(call, 2)));
  });
}

extern "C" PikaStatus pika_binding_music_ratchet(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.set_ratchet(
        PikaMidi::number(PikaMidi::argument(call, 0)),
        logo_midi::RatchetMode::kAddFractionalHit);
  });
}

extern "C" PikaStatus pika_binding_music_ratchet_spacing(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result,
                          [call](PikaMidi::MusicContext& context) {
    context.engine.set_ratchet(PikaMidi::number(PikaMidi::argument(call, 0)),
                               logo_midi::RatchetMode::kSpacingOnly);
  });
}

extern "C" PikaStatus pika_binding_music_swing(
    const PikaBindingCall* call, PikaBindingValue* result) {
  return PikaMidi::invoke(call, result, [call](PikaMidi::MusicContext& context) {
    context.engine.set_swing(PikaMidi::number(PikaMidi::argument(call, 0)));
  });
}

namespace PikaMidi {
namespace {

std::string compileError(PikaStatus status, const PikaDiagnostic& diagnostic) {
  std::ostringstream message;
  message << pika_status_name(status);
  if (diagnostic.line != 0) {
    message << " at line " << diagnostic.line;
    if (diagnostic.column != 0) {
      message << ", column " << diagnostic.column;
    }
  }
  return message.str();
}

}  // namespace

struct PreparedMusicScript::Impl {
  explicit Impl(std::string_view input, double tempo,
                MusicScriptProfile script_profile)
      : source(input),
        source_view(source),
        initial_tempo(tempo),
        profile(script_profile) {
    prepare();
  }

  ~Impl() {
    if (compiled != nullptr) {
      pika_compiled_module_destroy(compiled);
    }
  }

  void prepare() {
    if (source.empty()) {
      error = "The Python script is empty.";
      return;
    }
    if (source.size() > kMaximumSourceBytes) {
      error = "The script is limited to 64 KiB.";
      return;
    }
    try {
      music_context.engine.set_tempo(initial_tempo);
    } catch (const std::exception& exception) {
      error = exception.what();
      return;
    }

    math_module = *pika_binding_module__math();
    random_module = *pika_binding_module__random();
    music_module = *pika_binding_module_music();
    if (profile == MusicScriptProfile::DelayTaps) {
      std::uint16_t allowed_count = 0;
      for (std::uint16_t index = 0; index < music_module.function_count;
           ++index) {
        const auto& function = music_module.functions[index];
        if (isDelayTapMusicFunction(function.name)) {
          delay_tap_music_functions[allowed_count++] = function;
        }
      }
      music_module.functions = delay_tap_music_functions.data();
      music_module.function_count = allowed_count;
    }
    music_module.context = &music_context;
    modules = {&math_module, &music_module, &random_module};

    PikaStatus status =
        pika_binding_registry_initialize(&registry, modules.data(),
                                         static_cast<std::uint16_t>(modules.size()));
    if (status == PIKA_STATUS_OK) {
      status = pika_binding_registry_register(&registry, &music_module);
    }
    if (status == PIKA_STATUS_OK) {
      status = pika_binding_registry_register(&registry, &math_module);
    }
    if (status == PIKA_STATUS_OK) {
      status = pika_binding_registry_register(&registry, &random_module);
    }
    if (status != PIKA_STATUS_OK) {
      error = pika_status_name(status);
      return;
    }

    PikaFrontendConfig frontend_config{};
    frontend_config.enabled =
        PIKA_CAPABILITY_BINDING_DEFAULT |
        (PIKA_CAPABILITY_OBJECT_CLASS & PIKA_CAPABILITY_PROVIDED);
    frontend_config.bindings = &registry;
    PikaDiagnostic diagnostic{};
    PikaModuleProvider provider{loadScript, releaseScript, &source_view};
    status = pika_module_graph_compile("__main__", &provider, &frontend_config,
                                       &compiled, &diagnostic);
    if (status != PIKA_STATUS_OK || compiled == nullptr) {
      error = compileError(status, diagnostic);
      return;
    }

    status = pika_program_storage_requirements(
        pika_compiled_module_program(compiled), &requirements);
    if (status != PIKA_STATUS_OK) {
      error = pika_status_name(status);
      pika_compiled_module_destroy(compiled);
      compiled = nullptr;
      return;
    }

    frames.resize(requirements.frame_bytes);
    values.resize(requirements.value_count);
    typed_values.resize(requirements.typed_value_count);
    object_slots.resize(requirements.object_slot_count);
    object_arena.resize(requirements.object_bytes);
    binding_values.resize(requirements.binding_value_count);
    binding_objects.resize(requirements.binding_object_count);
  }

  ScriptResult execute() {
    ScriptResult output;
    if (compiled == nullptr) {
      output.error = error.empty() ? "The prepared script is unavailable."
                                   : error;
      return output;
    }

    music_context.engine = logo_midi::MusicEngine{};
    music_context.waits.clear();
    music_context.callback_error.clear();
    try {
      music_context.engine.set_tempo(initial_tempo);
    } catch (const std::exception& exception) {
      output.error = exception.what();
      return output;
    }

    PikaObjectStorage object_storage{};
    PikaObjectStorage* object_storage_pointer = nullptr;
    if (requirements.object_slot_count > 0) {
      object_storage.slots = object_slots.data();
      object_storage.capacity = requirements.object_slot_count;
      object_storage.arena = object_arena.data();
      object_storage.arena_capacity = requirements.object_bytes;
      object_storage.slot_limit = requirements.object_slot_count;
      object_storage.arena_limit =
          std::min(requirements.object_bytes, kObjectArenaLimit);
      object_storage_pointer = &object_storage;
    }

    PikaStorage storage{};
    storage.frames = frames.data();
    storage.frame_bytes = requirements.frame_bytes;
    storage.values = values.data();
    storage.value_capacity = requirements.value_count;
    storage.typed_values = typed_values.data();
    storage.typed_value_capacity = requirements.typed_value_count;
    storage.objects = object_storage_pointer;
    storage.instruction_limit = kInstructionLimit;

    PikaBindingStorage binding_storage{};
    PikaBindingStorage* binding_storage_pointer = nullptr;
    if (requirements.binding_value_count > 0 ||
        requirements.binding_object_count > 0) {
      binding_storage.values = binding_values.data();
      binding_storage.value_capacity = requirements.binding_value_count;
      binding_storage.objects = binding_objects.data();
      binding_storage.object_capacity = requirements.binding_object_count;
      binding_storage_pointer = &binding_storage;
    }

    const PikaArguments arguments{nullptr, 0};
    PikaResult result{};
    PikaMetrics metrics{};
    const PikaStatus status = pika_program_execute_bound(
        pika_compiled_module_program(compiled), &arguments, &storage,
        binding_storage_pointer, nullptr, &result, &metrics);
    output.instruction_count = metrics.instruction_count;
    if (status != PIKA_STATUS_OK) {
      if (!music_context.callback_error.empty()) {
        output.error = music_context.callback_error;
      } else if (metrics.instruction_count > kInstructionLimit) {
        output.error = "Script exceeded the 1,000,000 instruction safety limit.";
      } else {
        output.error = pika_status_name(status);
      }
    } else {
      music_context.engine.sort_events();
      const double cycle_beats = music_context.engine.beat_position();
      if (!music_context.engine.events().empty() &&
          cycle_beats < kMinimumCycleBeats) {
        output.error = "A repeating loop with MIDI events must be at least "
                       "1/64 beat long.";
      } else if (cycle_beats > kMaximumCycleBeats) {
        output.error = "The loop exceeds the 100,000 beat safety limit.";
      } else if (music_context.engine.events().size() > kMaximumMidiEvents) {
        output.error = "Script generated more than 8,192 MIDI events.";
      } else {
        try {
          output.plan.events = music_context.engine.events();
          output.plan.tempo_changes = music_context.engine.tempo_changes();
          output.plan.cycle_beats = cycle_beats;
          buildClockSegments(music_context, cycle_beats, output.plan);
          output.succeeded = true;
        } catch (const std::exception& exception) {
          output.error = exception.what();
        }
      }
    }
    if (object_storage_pointer != nullptr) {
      pika_object_storage_release(object_storage_pointer);
    }
    return output;
  }

  std::string source;
  std::string_view source_view;
  double initial_tempo = 120.0;
  MusicScriptProfile profile = MusicScriptProfile::PyLogoGroove;
  MusicContext music_context;
  PikaBindingModule math_module{};
  PikaBindingModule music_module{};
  PikaBindingModule random_module{};
  std::array<const PikaBindingModule*, 3> modules{};
  std::array<PikaBindingCallable, 12> delay_tap_music_functions{};
  PikaBindingRegistry registry{};
  PikaCompiledModule* compiled = nullptr;
  PikaProgramRequirements requirements{};
  std::vector<std::uint8_t> frames;
  std::vector<std::int64_t> values;
  std::vector<PikaRuntimeValue> typed_values;
  std::vector<PikaObjectSlot> object_slots;
  std::vector<std::uint8_t> object_arena;
  std::vector<PikaBindingValue> binding_values;
  std::vector<PikaBindingObject> binding_objects;
  std::string error;
};

PreparedMusicScript::PreparedMusicScript(std::string_view source,
                                         double initial_tempo,
                                         MusicScriptProfile profile)
    : impl_(std::make_unique<Impl>(source, initial_tempo, profile)) {}

PreparedMusicScript::~PreparedMusicScript() = default;
PreparedMusicScript::PreparedMusicScript(PreparedMusicScript&&) noexcept =
    default;
PreparedMusicScript& PreparedMusicScript::operator=(
    PreparedMusicScript&&) noexcept = default;

bool PreparedMusicScript::is_valid() const noexcept {
  return impl_ != nullptr && impl_->compiled != nullptr;
}

const std::string& PreparedMusicScript::error() const noexcept {
  static const std::string moved_error = "The prepared script was moved.";
  return impl_ == nullptr ? moved_error : impl_->error;
}

ScriptResult PreparedMusicScript::run() {
  if (impl_ == nullptr) {
    ScriptResult output;
    output.error = error();
    return output;
  }
  return impl_->execute();
}

ScriptResult compileMusicScript(std::string_view source, double initial_tempo,
                                MusicScriptProfile profile) {
  PreparedMusicScript prepared(source, initial_tempo, profile);
  if (!prepared.is_valid()) {
    ScriptResult output;
    output.error = prepared.error();
    return output;
  }
  return prepared.run();
}

std::vector<std::uint8_t> encodeMidiPlan(const MidiPlan& plan) {
  if (plan.events.size() > kMaximumMidiEvents ||
      plan.tempo_changes.empty() ||
      plan.tempo_changes.size() > kMaximumTempoChanges ||
      plan.clock_segments.size() > kMaximumClockSegments ||
      !std::isfinite(plan.cycle_beats) || plan.cycle_beats < 0.0 ||
      plan.cycle_beats > kMaximumCycleBeats ||
      (!plan.events.empty() && plan.cycle_beats < kMinimumCycleBeats)) {
    throw std::invalid_argument("The MIDI plan exceeds its safety limits.");
  }
  std::size_t clock_event_count = 0;
  double clock_beat_count = 0.0;
  for (const auto& segment : plan.clock_segments) {
    if (!std::isfinite(segment.beat_length) || segment.beat_length < 0.0 ||
        !std::isfinite(segment.wait_seconds) || segment.wait_seconds < 0.0 ||
        segment.beat_events.size() + segment.wait_events.size() >
            kMaximumMidiEvents - clock_event_count) {
      throw std::invalid_argument("The clock-time MIDI plan is invalid.");
    }
    clock_event_count +=
        segment.beat_events.size() + segment.wait_events.size();
    clock_beat_count += segment.beat_length;
    if (!std::isfinite(clock_beat_count) ||
        clock_beat_count > kMaximumCycleBeats) {
      throw std::invalid_argument("The clock-time MIDI plan is too long.");
    }
    for (const auto& event : segment.beat_events) {
      if (!std::isfinite(event.position) || event.position < 0.0 ||
          event.position > segment.beat_length) {
        throw std::invalid_argument("The clock-time beat event is invalid.");
      }
    }
    for (const auto& event : segment.wait_events) {
      if (!std::isfinite(event.position) || event.position < 0.0 ||
          event.position > segment.wait_seconds) {
        throw std::invalid_argument("The clock-time WAIT event is invalid.");
      }
    }
  }
  const std::size_t byte_count =
      sizeof(WirePlanHeader) +
      plan.events.size() * sizeof(WireMidiEvent) +
      plan.tempo_changes.size() * sizeof(WireTempoChange) +
      plan.clock_segments.size() * sizeof(WireClockSegment) +
      clock_event_count * sizeof(WireMidiEvent);
  std::vector<std::uint8_t> bytes(byte_count);
  const WirePlanHeader header{
      kPlanMagic,
      kPlanVersion,
      0,
      static_cast<std::uint32_t>(plan.events.size()),
      static_cast<std::uint32_t>(plan.tempo_changes.size()),
      static_cast<std::uint32_t>(plan.clock_segments.size()),
      static_cast<std::uint32_t>(clock_event_count),
      plan.cycle_beats};
  std::memcpy(bytes.data(), &header, sizeof(header));
  std::size_t offset = sizeof(header);
  for (const auto& event : plan.events) {
    const WireMidiEvent wire{event.beat, event.status, event.data1,
                             event.data2, 0};
    std::memcpy(bytes.data() + offset, &wire, sizeof(wire));
    offset += sizeof(wire);
  }
  for (const auto& tempo : plan.tempo_changes) {
    const WireTempoChange wire{tempo.beat, tempo.beats_per_minute};
    std::memcpy(bytes.data() + offset, &wire, sizeof(wire));
    offset += sizeof(wire);
  }
  for (const auto& segment : plan.clock_segments) {
    const WireClockSegment wire{
        segment.beat_length,
        segment.wait_seconds,
        static_cast<std::uint32_t>(segment.beat_events.size()),
        static_cast<std::uint32_t>(segment.wait_events.size())};
    std::memcpy(bytes.data() + offset, &wire, sizeof(wire));
    offset += sizeof(wire);
    for (const auto& event : segment.beat_events) {
      const WireMidiEvent clock_event{
          event.position, event.event.status, event.event.data1,
          event.event.data2, 0};
      std::memcpy(bytes.data() + offset, &clock_event, sizeof(clock_event));
      offset += sizeof(clock_event);
    }
    for (const auto& event : segment.wait_events) {
      const WireMidiEvent clock_event{
          event.position, event.event.status, event.event.data1,
          event.event.data2, 0};
      std::memcpy(bytes.data() + offset, &clock_event, sizeof(clock_event));
      offset += sizeof(clock_event);
    }
  }
  return bytes;
}

bool decodeMidiPlan(const void* bytes, std::size_t byte_count, MidiPlan& plan,
                    std::string& error) {
  if (bytes == nullptr || byte_count < sizeof(WirePlanHeader)) {
    error = "The MIDI plan message is incomplete.";
    return false;
  }

  WirePlanHeader header{};
  std::memcpy(&header, bytes, sizeof(header));
  if (header.magic != kPlanMagic || header.version != kPlanVersion ||
      header.reserved != 0 ||
      header.event_count > kMaximumMidiEvents || header.tempo_count == 0 ||
      header.tempo_count > kMaximumTempoChanges ||
      header.clock_segment_count > kMaximumClockSegments ||
      header.clock_event_count > kMaximumMidiEvents ||
      !std::isfinite(header.cycle_beats) || header.cycle_beats < 0.0 ||
      header.cycle_beats > kMaximumCycleBeats ||
      (header.event_count > 0 &&
       header.cycle_beats < kMinimumCycleBeats)) {
    error = "The MIDI plan header is invalid.";
    return false;
  }
  const std::uint64_t expected_bytes =
      sizeof(WirePlanHeader) +
      static_cast<std::uint64_t>(header.event_count) *
          sizeof(WireMidiEvent) +
      static_cast<std::uint64_t>(header.tempo_count) *
          sizeof(WireTempoChange) +
      static_cast<std::uint64_t>(header.clock_segment_count) *
          sizeof(WireClockSegment) +
      static_cast<std::uint64_t>(header.clock_event_count) *
          sizeof(WireMidiEvent);
  if (expected_bytes != byte_count) {
    error = "The MIDI plan message has an invalid size.";
    return false;
  }

  MidiPlan decoded;
  decoded.cycle_beats = header.cycle_beats;
  decoded.events.reserve(header.event_count);
  decoded.tempo_changes.reserve(header.tempo_count);
  decoded.clock_segments.reserve(header.clock_segment_count);
  const auto* payload = static_cast<const std::uint8_t*>(bytes);
  std::size_t offset = sizeof(WirePlanHeader);
  for (std::uint32_t i = 0; i < header.event_count; ++i) {
    WireMidiEvent event{};
    std::memcpy(&event, payload + offset, sizeof(event));
    offset += sizeof(event);
    const auto family = event.status & 0xf0;
    if (!std::isfinite(event.beat) || event.beat < 0.0 ||
        event.beat > decoded.cycle_beats ||
        (family != 0x80 && family != 0x90 && family != 0xb0 &&
         family != 0xc0 && family != 0xe0) ||
        event.data1 > 127 || event.data2 > 127) {
      error = "The MIDI plan contains an invalid event.";
      return false;
    }
    decoded.events.push_back(
        {event.beat, event.status, event.data1, event.data2});
  }
  for (std::uint32_t i = 0; i < header.tempo_count; ++i) {
    WireTempoChange tempo{};
    std::memcpy(&tempo, payload + offset, sizeof(tempo));
    offset += sizeof(tempo);
    if (!std::isfinite(tempo.beat) || tempo.beat < 0.0 ||
        tempo.beat > decoded.cycle_beats ||
        !std::isfinite(tempo.beats_per_minute) ||
        tempo.beats_per_minute < 1.0 || tempo.beats_per_minute > 1000.0 ||
        (!decoded.tempo_changes.empty() &&
         tempo.beat < decoded.tempo_changes.back().beat)) {
      error = "The MIDI plan contains an invalid tempo map.";
      return false;
    }
    decoded.tempo_changes.push_back(
        {tempo.beat, tempo.beats_per_minute});
  }
  std::uint64_t decoded_clock_event_count = 0;
  double decoded_clock_beats = 0.0;
  for (std::uint32_t i = 0; i < header.clock_segment_count; ++i) {
    WireClockSegment wire_segment{};
    std::memcpy(&wire_segment, payload + offset, sizeof(wire_segment));
    offset += sizeof(wire_segment);
    decoded_clock_event_count += wire_segment.beat_event_count;
    decoded_clock_event_count += wire_segment.wait_event_count;
    decoded_clock_beats += wire_segment.beat_length;
    if (!std::isfinite(wire_segment.beat_length) ||
        wire_segment.beat_length < 0.0 ||
        !std::isfinite(wire_segment.wait_seconds) ||
        wire_segment.wait_seconds < 0.0 ||
        decoded_clock_event_count > header.clock_event_count ||
        decoded_clock_beats > kMaximumCycleBeats) {
      error = "The clock-time segment is invalid.";
      return false;
    }

    MidiPlan::ClockSegment segment;
    segment.beat_length = wire_segment.beat_length;
    segment.wait_seconds = wire_segment.wait_seconds;
    segment.beat_events.reserve(wire_segment.beat_event_count);
    segment.wait_events.reserve(wire_segment.wait_event_count);
    const auto read_clock_events =
        [&](std::uint32_t count, double max_position,
            std::vector<MidiPlan::ClockEvent>& destination) {
          for (std::uint32_t event_index = 0; event_index < count;
               ++event_index) {
            WireMidiEvent event{};
            std::memcpy(&event, payload + offset, sizeof(event));
            offset += sizeof(event);
            const auto family = event.status & 0xf0;
            if (!std::isfinite(event.beat) || event.beat < 0.0 ||
                event.beat > max_position || event.reserved != 0 ||
                (family != 0x80 && family != 0x90 && family != 0xb0 &&
                 family != 0xc0 && family != 0xe0) ||
                event.data1 > 127 || event.data2 > 127) {
              return false;
            }
            destination.push_back(
                {event.beat,
                 {event.beat, event.status, event.data1, event.data2}});
          }
          return true;
        };
    if (!read_clock_events(wire_segment.beat_event_count,
                           segment.beat_length, segment.beat_events) ||
        !read_clock_events(wire_segment.wait_event_count,
                           segment.wait_seconds, segment.wait_events)) {
      error = "The clock-time plan contains an invalid MIDI event.";
      return false;
    }
    decoded.clock_segments.push_back(std::move(segment));
  }
  if (decoded_clock_event_count != header.clock_event_count) {
    error = "The clock-time plan event count is inconsistent.";
    return false;
  }
  plan = std::move(decoded);
  error.clear();
  return true;
}

}  // namespace PikaMidi
