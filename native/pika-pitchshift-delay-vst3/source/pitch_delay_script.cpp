#include "pitch_delay_plan.hpp"

#include "_math_binding.h"
#include "_random_binding.h"
#include "pika_binding.h"
#include "pika_frontend.h"
#include "pika_kernel.h"
#include "pika_music_runtime.hpp"
extern "C" {
#include "pikapython_modules.h"
}

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <memory>
#include <new>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace PyShiftDelay {
namespace {

constexpr std::size_t kMaximumSourceBytes = 64 * 1024;
constexpr std::uint64_t kInstructionLimit = 250000;
constexpr double kMinimumSwingPercent = 50.0;
constexpr double kMaximumSwingPercent = 75.0;
constexpr double kMaximumRatchetDensity = 16.0;
constexpr double kMusicTapFeedback = 0.25;
constexpr std::uint32_t kFrameStorageLimit = 1024 * 1024;
constexpr std::uint32_t kObjectArenaLimit = 2 * 1024 * 1024;
constexpr std::uint32_t kValueCountLimit = 4096;
constexpr std::uint16_t kObjectSlotLimit = 2048;
constexpr std::uint16_t kBindingObjectLimit = 256;
constexpr char kMathModuleSource[] =
    "import _math\n"
    "pi = _math.pi\n"
    "e = _math.e\n"
    "def sin(x):\n"
    "    return _math.sin(x)\n"
    "def cos(x):\n"
    "    return _math.cos(x)\n"
    "def tan(x):\n"
    "    return _math.tan(x)\n"
    "def sqrt(x):\n"
    "    return _math.sqrt(x)\n"
    "def fabs(x):\n"
    "    return _math.fabs(x)\n"
    "def floor(x):\n"
    "    return _math.floor(x)\n"
    "def ceil(x):\n"
    "    return _math.ceil(x)\n"
    "def exp(x):\n"
    "    return _math.exp(x)\n"
    "def log(x):\n"
    "    return _math.log(x)\n"
    "def pow(x, y):\n"
    "    return _math.pow(x, y)\n";

enum class ScriptFailure : std::uint8_t {
  None,
  InvalidArguments,
  InvalidNumber,
  InvalidTime,
  InvalidPitch,
  InvalidFeedback,
  InvalidLevel,
  InvalidSwing,
  InvalidRatchet,
  RatchetRequiresBeatTap,
  RatchetSubdivisionTooShort,
  TooManyTaps,
};

enum class RatchetMode : std::uint8_t {
  AddFractionalHit,
  SpacingOnly,
};

struct ScriptContext {
  DelayPlan* plan = nullptr;
  ScriptFailure failure = ScriptFailure::None;
  double swing_percent = 50.0;
  double ratchet_density = 1.0;
  RatchetMode ratchet_mode = RatchetMode::AddFractionalHit;
  bool ratchet_pending = false;
};

double applySwing(double beat, double first_eighth_ratio) {
  const double whole_beats = std::floor(beat);
  const double eighth_position = beat - whole_beats;
  if (eighth_position <= 0.5) {
    return whole_beats + eighth_position * first_eighth_ratio * 2.0;
  }
  return whole_beats + first_eighth_ratio +
         (eighth_position - 0.5) * (1.0 - first_eighth_ratio) * 2.0;
}

PikaStatus getNumber(const PikaBindingCall* call, std::uint8_t index,
                     double* output) {
  if (call == nullptr || output == nullptr || call->arguments == nullptr ||
      index >= call->argument_count) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  const auto& value = call->arguments[index];
  switch (value.kind) {
    case PIKA_BINDING_VALUE_INTEGER:
      *output = static_cast<double>(value.as.integer);
      break;
    case PIKA_BINDING_VALUE_BOOLEAN:
      *output = value.as.boolean != 0 ? 1.0 : 0.0;
      break;
    case PIKA_BINDING_VALUE_FLOAT:
      *output = value.as.floating;
      break;
    default:
      return PIKA_STATUS_TYPE_MISMATCH;
  }
  return std::isfinite(*output) ? PIKA_STATUS_OK : PIKA_STATUS_VALUE_ERROR;
}

PikaStatus appendTap(const PikaBindingCall* call, PikaBindingValue* result,
                    TimeUnit time_unit) {
  if (call == nullptr || result == nullptr || call->argument_count != 4 ||
      call->arguments == nullptr || call->module_context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  auto* context = static_cast<ScriptContext*>(call->module_context);
  if (context->plan == nullptr) {
    context->failure = ScriptFailure::InvalidArguments;
    return PIKA_STATUS_INVALID_ARGUMENT;
  }

  std::array<double, 4> values{};
  for (std::uint8_t index = 0; index < values.size(); ++index) {
    const auto status = getNumber(call, index, &values[index]);
    if (status != PIKA_STATUS_OK) {
      context->failure = ScriptFailure::InvalidNumber;
      return status;
    }
  }

  const double maximum_time = time_unit == TimeUnit::Beats
                                 ? kMaximumTapBeats
                                 : kMaximumTapMilliseconds;
  const double minimum_time =
      time_unit == TimeUnit::Beats ? 1.0 / 64.0 : 10.0;
  if (values[0] < minimum_time || values[0] > maximum_time) {
    context->failure = ScriptFailure::InvalidTime;
    return PIKA_STATUS_VALUE_ERROR;
  }
  if (values[1] < -kMaximumPitchSemitones ||
      values[1] > kMaximumPitchSemitones) {
    context->failure = ScriptFailure::InvalidPitch;
    return PIKA_STATUS_VALUE_ERROR;
  }
  if (values[2] < 0.0 || values[2] > 0.95) {
    context->failure = ScriptFailure::InvalidFeedback;
    return PIKA_STATUS_VALUE_ERROR;
  }
  if (values[3] < 0.0 || values[3] > 2.0) {
    context->failure = ScriptFailure::InvalidLevel;
    return PIKA_STATUS_VALUE_ERROR;
  }
  if (context->ratchet_pending && time_unit != TimeUnit::Beats) {
    context->failure = ScriptFailure::RatchetRequiresBeatTap;
    return PIKA_STATUS_VALUE_ERROR;
  }

  const bool ratcheted = context->ratchet_pending;
  const double density = context->ratchet_density;
  const auto hit_count = ratcheted
                             ? static_cast<std::size_t>(
                                   context->ratchet_mode ==
                                           RatchetMode::AddFractionalHit
                                       ? std::ceil(density)
                                       : std::floor(density))
                             : std::size_t{1};
  const auto delay_count = ratcheted ? hit_count - 1 : std::size_t{1};
  if (context->plan->tap_count + delay_count > kMaximumDelayTaps) {
    context->failure = ScriptFailure::TooManyTaps;
    return PIKA_STATUS_VALUE_ERROR;
  }

  const double ratchet_spacing = ratcheted ? values[0] / density : values[0];
  const double swing_ratio = context->swing_percent / 100.0;
  for (std::size_t hit = 0; hit < delay_count; ++hit) {
    double tap_time = ratcheted
                          ? static_cast<double>(hit + 1) * ratchet_spacing
                          : values[0];
    if (time_unit == TimeUnit::Beats) {
      tap_time = applySwing(tap_time, swing_ratio);
    }
    if (tap_time < minimum_time || tap_time > maximum_time) {
      context->failure = ratcheted
                             ? ScriptFailure::RatchetSubdivisionTooShort
                             : ScriptFailure::InvalidTime;
      return PIKA_STATUS_VALUE_ERROR;
    }
    auto& tap = context->plan->taps[context->plan->tap_count++];
    tap.time = tap_time;
    tap.time_unit = time_unit;
    tap.semitones = values[1];
    tap.feedback = values[2];
    tap.level = values[3];
  }
  context->ratchet_pending = false;
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

PikaStatus addTapMilliseconds(const PikaBindingCall* call,
                              PikaBindingValue* result) {
  return appendTap(call, result, TimeUnit::Milliseconds);
}

PikaStatus addTapBeats(const PikaBindingCall* call,
                       PikaBindingValue* result) {
  return appendTap(call, result, TimeUnit::Beats);
}

PikaStatus setSwing(const PikaBindingCall* call, PikaBindingValue* result) {
  if (call == nullptr || result == nullptr || call->argument_count != 1 ||
      call->module_context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  auto* context = static_cast<ScriptContext*>(call->module_context);
  double percent = 0.0;
  const auto status = getNumber(call, 0, &percent);
  if (status != PIKA_STATUS_OK) {
    context->failure = ScriptFailure::InvalidNumber;
    return status;
  }
  if (percent < kMinimumSwingPercent || percent > kMaximumSwingPercent) {
    context->failure = ScriptFailure::InvalidSwing;
    return PIKA_STATUS_VALUE_ERROR;
  }
  context->swing_percent = percent;
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

PikaStatus setRatchet(const PikaBindingCall* call, PikaBindingValue* result,
                     RatchetMode mode) {
  if (call == nullptr || result == nullptr || call->argument_count != 1 ||
      call->module_context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  auto* context = static_cast<ScriptContext*>(call->module_context);
  double density = 0.0;
  const auto status = getNumber(call, 0, &density);
  if (status != PIKA_STATUS_OK) {
    context->failure = ScriptFailure::InvalidNumber;
    return status;
  }
  if (density < 1.0 || density > kMaximumRatchetDensity) {
    context->failure = ScriptFailure::InvalidRatchet;
    return PIKA_STATUS_VALUE_ERROR;
  }
  context->ratchet_density = density;
  context->ratchet_mode = mode;
  context->ratchet_pending = true;
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

PikaStatus addRatchet(const PikaBindingCall* call, PikaBindingValue* result) {
  return setRatchet(call, result, RatchetMode::AddFractionalHit);
}

PikaStatus addRatchetSpacing(const PikaBindingCall* call,
                             PikaBindingValue* result) {
  return setRatchet(call, result, RatchetMode::SpacingOnly);
}

const PikaBindingValueKind kTapArgumentKinds[] = {
    PIKA_BINDING_VALUE_ANY,
    PIKA_BINDING_VALUE_ANY,
    PIKA_BINDING_VALUE_ANY,
    PIKA_BINDING_VALUE_ANY,
};
const PikaBindingValueKind kSingleArgumentKinds[] = {
    PIKA_BINDING_VALUE_ANY,
};
const char* const kMillisecondsArgumentNames[] = {
    "milliseconds", "semitones", "feedback", "level"};
const char* const kBeatsArgumentNames[] = {
    "beats", "semitones", "feedback", "level"};
const char* const kSwingArgumentNames[] = {"percent"};
const char* const kRatchetArgumentNames[] = {"density"};
const PikaBindingCallable kDelayFunctions[] = {
    {sizeof(PikaBindingCallable),
     "tap_ms",
     PIKA_BINDING_CALL_FUNCTION,
     kTapArgumentKinds,
     4,
     PIKA_BINDING_VALUE_NONE,
     addTapMilliseconds,
     kMillisecondsArgumentNames,
     nullptr,
     4,
     UINT16_MAX,
     0},
    {sizeof(PikaBindingCallable),
     "tap_beats",
     PIKA_BINDING_CALL_FUNCTION,
     kTapArgumentKinds,
     4,
     PIKA_BINDING_VALUE_NONE,
     addTapBeats,
     kBeatsArgumentNames,
     nullptr,
     4,
     UINT16_MAX,
      0},
    {sizeof(PikaBindingCallable),
     "swing",
     PIKA_BINDING_CALL_FUNCTION,
     kSingleArgumentKinds,
     1,
     PIKA_BINDING_VALUE_NONE,
     setSwing,
     kSwingArgumentNames,
     nullptr,
     1,
     UINT16_MAX,
     0},
    {sizeof(PikaBindingCallable),
     "ratchet",
     PIKA_BINDING_CALL_FUNCTION,
     kSingleArgumentKinds,
     1,
     PIKA_BINDING_VALUE_NONE,
     addRatchet,
     kRatchetArgumentNames,
     nullptr,
     1,
     UINT16_MAX,
     0},
    {sizeof(PikaBindingCallable),
     "ratchet_spacing",
     PIKA_BINDING_CALL_FUNCTION,
     kSingleArgumentKinds,
     1,
     PIKA_BINDING_VALUE_NONE,
     addRatchetSpacing,
     kRatchetArgumentNames,
     nullptr,
     1,
     UINT16_MAX,
     0},
};

PikaStatus loadScript(void* opaque, const char* module_name,
                      const char** source, std::size_t* length) {
  if (opaque == nullptr || module_name == nullptr || source == nullptr ||
      length == nullptr) {
    return PIKA_STATUS_MODULE_NOT_FOUND;
  }
  if (std::strcmp(module_name, "__main__") == 0) {
    const auto* script = static_cast<const std::string_view*>(opaque);
    *source = script->data();
    *length = script->size();
    return PIKA_STATUS_OK;
  }
  if (std::strcmp(module_name, "math") == 0) {
    *source = kMathModuleSource;
    *length = sizeof(kMathModuleSource) - 1;
    return PIKA_STATUS_OK;
  }
  if (std::strcmp(module_name, "random") == 0) {
    for (std::size_t index = 0; index < pika_python_frozen_module_count;
         ++index) {
      const auto& module = pika_python_frozen_modules[index];
      if (module.name != nullptr &&
          std::strcmp(module.name, "random") == 0 &&
          module.format == PIKA_FROZEN_MODULE_SOURCE) {
        *source = reinterpret_cast<const char*>(module.data);
        *length = module.size;
        return PIKA_STATUS_OK;
      }
    }
  }
  return PIKA_STATUS_MODULE_NOT_FOUND;
}

void releaseScript(void*, const char*) {}

std::string diagnosticMessage(PikaStatus status,
                              const PikaDiagnostic& diagnostic) {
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

const char* failureMessage(ScriptFailure failure) noexcept {
  switch (failure) {
    case ScriptFailure::InvalidArguments:
      return "Each delay command needs four numeric arguments.";
    case ScriptFailure::InvalidNumber:
      return "Delay arguments must be finite numbers.";
    case ScriptFailure::InvalidTime:
      return "Delay time must be 10–4000 ms or 1/64–4 beats.";
    case ScriptFailure::InvalidPitch:
      return "Pitch shift must be between -12 and +12 semitones.";
    case ScriptFailure::InvalidFeedback:
      return "Feedback must be between 0 and 0.95.";
    case ScriptFailure::InvalidLevel:
      return "Tap level must be between 0 and 2.";
    case ScriptFailure::InvalidSwing:
      return "Swing must be between 50 and 75 percent.";
    case ScriptFailure::InvalidRatchet:
      return "Ratchet density must be between 1 and 16.";
    case ScriptFailure::RatchetRequiresBeatTap:
      return "Ratchet commands must be followed by delay.tap_beats().";
    case ScriptFailure::RatchetSubdivisionTooShort:
      return "A ratchet subdivision must be at least 1/64 beat.";
    case ScriptFailure::TooManyTaps:
      return "A script can define at most 16 delay taps.";
    case ScriptFailure::None:
      break;
  }
  return "The delay script failed.";
}

ScriptCompileResult runScript(std::string_view source) {
  ScriptCompileResult output;
  if (source.empty()) {
    output.error = "The Python delay script is empty.";
    return output;
  }
  if (source.size() > kMaximumSourceBytes) {
    output.error = "The Python delay script is limited to 64 KiB.";
    return output;
  }

  PikaBindingModule math_module = *pika_binding_module__math();
  PikaBindingModule random_module = *pika_binding_module__random();
  ScriptContext context{&output.plan, ScriptFailure::None};
  PikaBindingModule delay_module{
      PIKA_BINDING_SCHEMA_VERSION,
      sizeof(PikaBindingModule),
      "delay",
      kDelayFunctions,
      static_cast<std::uint16_t>(std::size(kDelayFunctions)),
      nullptr,
      0,
      &context,
      nullptr,
      0};
  std::array<const PikaBindingModule*, 3> module_pointers{
      &math_module, &random_module, &delay_module};
  PikaBindingRegistry registry{};
  auto status = pika_binding_registry_initialize(
      &registry, module_pointers.data(),
      static_cast<std::uint16_t>(module_pointers.size()));
  if (status == PIKA_STATUS_OK) {
    status = pika_binding_registry_register(&registry, &math_module);
  }
  if (status == PIKA_STATUS_OK) {
    status = pika_binding_registry_register(&registry, &random_module);
  }
  if (status == PIKA_STATUS_OK) {
    status = pika_binding_registry_register(&registry, &delay_module);
  }
  if (status != PIKA_STATUS_OK) {
    output.error = pika_status_name(status);
    return output;
  }

  PikaFrontendConfig frontend_config{};
  frontend_config.enabled =
      PIKA_CAPABILITY_BINDING_DEFAULT |
      (PIKA_CAPABILITY_OBJECT_CLASS & PIKA_CAPABILITY_PROVIDED);
  frontend_config.bindings = &registry;
  PikaDiagnostic diagnostic{};
  PikaCompiledModule* compiled = nullptr;
  std::string_view source_copy = source;
  PikaModuleProvider provider{loadScript, releaseScript, &source_copy};
  status = pika_module_graph_compile("__main__", &provider, &frontend_config,
                                     &compiled, &diagnostic);
  if (status != PIKA_STATUS_OK || compiled == nullptr) {
    output.error = diagnosticMessage(status, diagnostic);
    return output;
  }

  struct CompiledModuleGuard {
    PikaCompiledModule* module;
    ~CompiledModuleGuard() {
      if (module != nullptr) {
        pika_compiled_module_destroy(module);
      }
    }
  } compiled_guard{compiled};

  PikaProgramRequirements requirements{};
  status = pika_program_storage_requirements(
      pika_compiled_module_program(compiled), &requirements);
  if (status != PIKA_STATUS_OK) {
    output.error = pika_status_name(status);
    return output;
  }
  if (requirements.frame_bytes > kFrameStorageLimit ||
      requirements.value_count > kValueCountLimit ||
      requirements.typed_value_count > kValueCountLimit ||
      requirements.binding_value_count > kValueCountLimit ||
      requirements.object_slot_count > kObjectSlotLimit ||
      requirements.binding_object_count > kBindingObjectLimit ||
      requirements.object_bytes > kObjectArenaLimit) {
    output.error = "The Python script exceeds bounded runtime storage.";
    return output;
  }

  std::vector<std::uint8_t> frames(requirements.frame_bytes);
  std::vector<std::int64_t> values(requirements.value_count);
  std::vector<PikaRuntimeValue> typed_values(requirements.typed_value_count);
  std::vector<PikaObjectSlot> object_slots(requirements.object_slot_count);
  std::vector<std::uint8_t> object_arena(requirements.object_bytes);
  std::vector<PikaBindingValue> binding_values(
      requirements.binding_value_count);
  std::vector<PikaBindingObject> binding_objects(
      requirements.binding_object_count);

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
  status = pika_program_execute_bound(
      pika_compiled_module_program(compiled), &arguments, &storage,
      binding_storage_pointer, nullptr, &result, &metrics);
  if (object_storage_pointer != nullptr) {
    pika_object_storage_release(object_storage_pointer);
  }
  if (status != PIKA_STATUS_OK) {
    if (context.failure != ScriptFailure::None) {
      output.error = failureMessage(context.failure);
    } else if (metrics.instruction_count > kInstructionLimit) {
      output.error = "Python script exceeded the 250,000 instruction limit.";
    } else {
      output.error = pika_status_name(status);
    }
    return output;
  }
  if (output.plan.tap_count == 0) {
    output.error = "Add at least one delay.tap_ms() or delay.tap_beats() call.";
  }
  return output;
}

bool importsMusic(std::string_view source) {
  std::size_t line_start = 0;
  while (line_start <= source.size()) {
    const auto line_end = source.find('\n', line_start);
    auto line = source.substr(
        line_start, line_end == std::string_view::npos
                        ? source.size() - line_start
                        : line_end - line_start);
    while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) {
      line.remove_prefix(1);
    }
    if (!line.empty() && line.front() != '#') {
      constexpr std::string_view kImportMusic = "import music";
      constexpr std::string_view kFromMusic = "from music import";
      const bool direct_import =
          line.size() >= kImportMusic.size() &&
          line.substr(0, kImportMusic.size()) == kImportMusic &&
          (line.size() == kImportMusic.size() ||
           line[kImportMusic.size()] == ',' ||
           line[kImportMusic.size()] == ' ' ||
           line[kImportMusic.size()] == '\t' ||
           line[kImportMusic.size()] == '#');
      const bool from_import =
          line.size() >= kFromMusic.size() &&
          line.substr(0, kFromMusic.size()) == kFromMusic &&
          (line.size() == kFromMusic.size() ||
           line[kFromMusic.size()] == ' ' ||
           line[kFromMusic.size()] == '\t');
      if (direct_import || from_import) {
        return true;
      }
    }
    if (line_end == std::string_view::npos) {
      break;
    }
    line_start = line_end + 1;
  }
  return false;
}

ScriptCompileResult compileMusicTaps(std::string_view source,
                                     double initial_tempo) {
  ScriptCompileResult output;
  const auto music_result = PikaMidi::compileMusicScript(
      source, initial_tempo, PikaMidi::MusicScriptProfile::DelayTaps);
  if (!music_result.succeeded) {
    output.error = music_result.error.empty()
                       ? "The music script could not be prepared."
                       : music_result.error;
    return output;
  }

  struct ActiveNote {
    int pitch = 60;
    int velocity = 96;
  };
  std::vector<std::deque<ActiveNote>> active_notes(16 * 128);
  for (const auto& event : music_result.plan.events) {
    const auto message = event.status & 0xf0;
    const auto channel = event.status & 0x0f;
    const auto pitch = static_cast<std::size_t>(event.data1);
    if (pitch >= 128) {
      output.error = "A generated note pitch is outside the MIDI range.";
      return output;
    }
    const auto active_index = static_cast<std::size_t>(channel) * 128 + pitch;
    const bool note_on = message == 0x90 && event.data2 > 0;
    const bool note_off =
        message == 0x80 || (message == 0x90 && event.data2 == 0);
    if (note_on) {
      active_notes[active_index].push_back(
          {static_cast<int>(event.data1), static_cast<int>(event.data2)});
      continue;
    }
    if (!note_off) {
      continue;
    }
    auto& queued_notes = active_notes[active_index];
    if (queued_notes.empty()) {
      output.error = "A generated note end did not match a note start.";
      return output;
    }
    const auto note = queued_notes.front();
    queued_notes.pop_front();
    const int semitones = note.pitch - 60;
    if (semitones < -static_cast<int>(kMaximumPitchSemitones) ||
        semitones > static_cast<int>(kMaximumPitchSemitones)) {
      output.error =
          "Music pitches must be MIDI 48–72 to map into the +/-12 semitone "
          "delay range.";
      return output;
    }
    if (event.beat < 1.0 / 64.0 || event.beat > kMaximumTapBeats) {
      output.error =
          "Generated note ends must fall between 1/64 and 4 beats.";
      return output;
    }
    if (output.plan.tap_count >= kMaximumDelayTaps) {
      output.error = "A script can generate at most 16 delay taps.";
      return output;
    }
    auto& tap = output.plan.taps[output.plan.tap_count++];
    tap.time = event.beat;
    tap.time_unit = TimeUnit::Beats;
    tap.semitones = static_cast<double>(semitones);
    tap.feedback = kMusicTapFeedback;
    tap.level = static_cast<double>(note.velocity) / 127.0;
  }

  for (const auto& queued_notes : active_notes) {
    if (!queued_notes.empty()) {
      output.error = "Each generated music note must end before it becomes a tap.";
      return output;
    }
  }
  if (output.plan.tap_count == 0) {
    output.error = "Add at least one music.note() or music.chord() call.";
  }
  return output;
}

}  // namespace

ScriptCompileResult compileScript(std::string_view source,
                                  double initial_tempo) {
  try {
    if (importsMusic(source)) {
      return compileMusicTaps(source, initial_tempo);
    }
    return runScript(source);
  } catch (const std::bad_alloc&) {
    return {DelayPlan{}, "Not enough memory to compile the Python delay script."};
  } catch (...) {
    return {DelayPlan{}, "Unexpected error while compiling the Python delay script."};
  }
}

}  // namespace PyShiftDelay
