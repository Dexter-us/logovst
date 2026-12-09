#include "pika_audio_runtime.hpp"

#include "_math_binding.h"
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
#include <cstring>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace PikaMidi {
namespace {

constexpr std::size_t kMaximumSourceBytes = 64 * 1024;
constexpr std::uint64_t kAudioInstructionLimit = 250000;
constexpr std::uint32_t kAudioFrameStorageLimit = 1024 * 1024;
constexpr std::uint32_t kAudioObjectArenaLimit = 2 * 1024 * 1024;
constexpr std::uint32_t kAudioValueCountLimit = 4096;
constexpr std::uint16_t kAudioObjectSlotLimit = 2048;
constexpr std::uint16_t kAudioBindingObjectLimit = 256;
constexpr double kTwoPi = 6.283185307179586476925286766559;
constexpr double kMaximumSampleRate = 768000.0;

enum class AudioCallbackFailure : std::uint8_t {
  kNone,
  kInvalidArguments,
  kInvalidNumber,
  kFrequencyOutOfRange,
};

struct AudioBlockContext {
  float* output = nullptr;
  std::size_t frame_count = 0;
  double sample_rate = 0.0;
  double sine_phase = 0.0;
  AudioCallbackFailure callback_failure = AudioCallbackFailure::kNone;
};

PikaStatus audioNumber(const PikaBindingCall* call, std::uint8_t index,
                      double* number) {
  if (call == nullptr || number == nullptr || call->arguments == nullptr ||
      index >= call->argument_count) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  const auto& value = call->arguments[index];
  if (value.kind == PIKA_BINDING_VALUE_INTEGER) {
    *number = static_cast<double>(value.as.integer);
  } else if (value.kind == PIKA_BINDING_VALUE_BOOLEAN) {
    *number = value.as.boolean != 0 ? 1.0 : 0.0;
  } else if (value.kind == PIKA_BINDING_VALUE_FLOAT) {
    *number = value.as.floating;
  } else {
    return PIKA_STATUS_TYPE_MISMATCH;
  }
  return std::isfinite(*number) ? PIKA_STATUS_OK : PIKA_STATUS_VALUE_ERROR;
}

AudioBlockContext* audioContext(const PikaBindingCall* call,
                                std::uint8_t expected_arguments,
                                PikaBindingValue* result) {
  if (call == nullptr || result == nullptr ||
      call->argument_count != expected_arguments ||
      (expected_arguments > 0 && call->arguments == nullptr) ||
      call->module_context == nullptr) {
    return nullptr;
  }
  return static_cast<AudioBlockContext*>(call->module_context);
}

PikaStatus audioGain(const PikaBindingCall* call, PikaBindingValue* result) {
  auto* context = audioContext(call, 1, result);
  if (context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  double gain = 0.0;
  const auto status = audioNumber(call, 0, &gain);
  if (status != PIKA_STATUS_OK ||
      std::abs(gain) > std::numeric_limits<float>::max()) {
    context->callback_failure = AudioCallbackFailure::kInvalidNumber;
    return status == PIKA_STATUS_OK ? PIKA_STATUS_VALUE_ERROR : status;
  }
  const auto scalar = static_cast<float>(gain);
  for (std::size_t index = 0; index < context->frame_count; ++index) {
    context->output[index] *= scalar;
  }
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

PikaStatus audioOffset(const PikaBindingCall* call,
                       PikaBindingValue* result) {
  auto* context = audioContext(call, 1, result);
  if (context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  double offset = 0.0;
  const auto status = audioNumber(call, 0, &offset);
  if (status != PIKA_STATUS_OK ||
      std::abs(offset) > std::numeric_limits<float>::max()) {
    context->callback_failure = AudioCallbackFailure::kInvalidNumber;
    return status == PIKA_STATUS_OK ? PIKA_STATUS_VALUE_ERROR : status;
  }
  const auto scalar = static_cast<float>(offset);
  for (std::size_t index = 0; index < context->frame_count; ++index) {
    context->output[index] += scalar;
  }
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

PikaStatus audioSineMix(const PikaBindingCall* call,
                        PikaBindingValue* result) {
  auto* context = audioContext(call, 2, result);
  if (context == nullptr) {
    return PIKA_STATUS_INVALID_ARGUMENT;
  }
  double frequency = 0.0;
  double amplitude = 0.0;
  auto status = audioNumber(call, 0, &frequency);
  if (status == PIKA_STATUS_OK) {
    status = audioNumber(call, 1, &amplitude);
  }
  if (status != PIKA_STATUS_OK ||
      std::abs(amplitude) > std::numeric_limits<float>::max()) {
    context->callback_failure = AudioCallbackFailure::kInvalidNumber;
    return status == PIKA_STATUS_OK ? PIKA_STATUS_VALUE_ERROR : status;
  }
  if (frequency < 0.0 || frequency > context->sample_rate * 0.5) {
    context->callback_failure = AudioCallbackFailure::kFrequencyOutOfRange;
    return PIKA_STATUS_VALUE_ERROR;
  }

  const double phase_step = kTwoPi * frequency / context->sample_rate;
  double phase = context->sine_phase;
  for (std::size_t index = 0; index < context->frame_count; ++index) {
    context->output[index] +=
        static_cast<float>(std::sin(phase) * amplitude);
    phase += phase_step;
    if (phase >= kTwoPi) {
      phase -= kTwoPi;
    }
  }
  context->sine_phase = phase;
  result->kind = PIKA_BINDING_VALUE_NONE;
  return PIKA_STATUS_OK;
}

const PikaBindingValueKind kAudioOneNumber[] = {
    PIKA_BINDING_VALUE_ANY,
};
const PikaBindingValueKind kAudioTwoNumbers[] = {
    PIKA_BINDING_VALUE_ANY,
    PIKA_BINDING_VALUE_ANY,
};
const char* const kAudioGainNames[] = {"amount"};
const char* const kAudioOffsetNames[] = {"amount"};
const char* const kAudioSineMixNames[] = {"frequency_hz", "amplitude"};
const PikaBindingCallable kAudioFunctions[] = {
    {sizeof(PikaBindingCallable),
     "gain",
     PIKA_BINDING_CALL_FUNCTION,
     kAudioOneNumber,
     1,
     PIKA_BINDING_VALUE_NONE,
     audioGain,
     kAudioGainNames,
     nullptr,
     1,
     UINT16_MAX,
     0},
    {sizeof(PikaBindingCallable),
     "offset",
     PIKA_BINDING_CALL_FUNCTION,
     kAudioOneNumber,
     1,
     PIKA_BINDING_VALUE_NONE,
     audioOffset,
     kAudioOffsetNames,
     nullptr,
     1,
     UINT16_MAX,
     0},
    {sizeof(PikaBindingCallable),
     "sine_mix",
     PIKA_BINDING_CALL_FUNCTION,
     kAudioTwoNumbers,
     2,
     PIKA_BINDING_VALUE_NONE,
     audioSineMix,
     kAudioSineMixNames,
     nullptr,
     2,
     UINT16_MAX,
     0},
};

PikaStatus loadAudioScript(void* opaque, const char* module_name,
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

void releaseAudioScript(void*, const char*) {}

std::string compileError(PikaStatus status,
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

const char* callbackErrorMessage(AudioCallbackFailure failure) noexcept {
  switch (failure) {
    case AudioCallbackFailure::kInvalidArguments:
      return "An audio command received invalid arguments.";
    case AudioCallbackFailure::kInvalidNumber:
      return "Audio math parameters must be finite numbers.";
    case AudioCallbackFailure::kFrequencyOutOfRange:
      return "Sine frequency must be between zero and the Nyquist frequency.";
    case AudioCallbackFailure::kNone:
      break;
  }
  return "The audio command failed.";
}

}  // namespace

struct PreparedAudioScript::Impl {
  explicit Impl(std::string_view input) : source(input), source_view(source) {
    prepare();
  }

  ~Impl() {
    if (compiled != nullptr) {
      pika_compiled_module_destroy(compiled);
    }
  }

  void prepare() {
    if (source.empty()) {
      error = "The Python effect script is empty.";
      return;
    }
    if (source.size() > kMaximumSourceBytes) {
      error = "The Python effect script is limited to 64 KiB.";
      return;
    }

    math_module = *pika_binding_module__math();
    audio_module = {PIKA_BINDING_SCHEMA_VERSION,
                    sizeof(PikaBindingModule),
                    "audio",
                    kAudioFunctions,
                    static_cast<std::uint16_t>(
                        sizeof(kAudioFunctions) / sizeof(kAudioFunctions[0])),
                    nullptr,
                    0,
                    &audio_context,
                    nullptr,
                    0};
    module_pointers = {&math_module, &audio_module};

    PikaStatus status = pika_binding_registry_initialize(
        &registry, module_pointers.data(),
        static_cast<std::uint16_t>(module_pointers.size()));
    if (status == PIKA_STATUS_OK) {
      status = pika_binding_registry_register(&registry, &audio_module);
    }
    if (status == PIKA_STATUS_OK) {
      status = pika_binding_registry_register(&registry, &math_module);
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
    PikaModuleProvider provider{loadAudioScript, releaseAudioScript,
                                &source_view};
    status = pika_module_graph_compile("__main__", &provider,
                                       &frontend_config, &compiled,
                                       &diagnostic);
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

    if (requirements.frame_bytes > kAudioFrameStorageLimit ||
        requirements.value_count > kAudioValueCountLimit ||
        requirements.typed_value_count > kAudioValueCountLimit ||
        requirements.binding_value_count > kAudioValueCountLimit ||
        requirements.object_slot_count > kAudioObjectSlotLimit ||
        requirements.binding_object_count > kAudioBindingObjectLimit ||
        requirements.object_bytes > kAudioObjectArenaLimit) {
      error = "The Python effect script exceeds bounded runtime storage.";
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

  AudioProcessResult execute(const float* input, float* output,
                             std::size_t frame_count,
                             double sample_rate) noexcept {
    if (compiled == nullptr) {
      return {AudioProcessStatus::kNotPrepared, 0,
              "The audio script is not prepared."};
    }
    if (frame_count > kMaximumAudioBlockFrames) {
      return {AudioProcessStatus::kBlockTooLarge, 0,
              "Audio block exceeds the 4,096-frame limit."};
    }
    if (frame_count > 0 && (input == nullptr || output == nullptr)) {
      return {AudioProcessStatus::kInvalidBuffer, 0,
              "Audio buffers are required for a non-empty block."};
    }
    if (!std::isfinite(sample_rate) || sample_rate <= 0.0 ||
        sample_rate > kMaximumSampleRate) {
      return {AudioProcessStatus::kInvalidSampleRate, 0,
              "Sample rate must be between 0 and 768,000 Hz."};
    }

    const std::size_t byte_count = frame_count * sizeof(float);
    if (byte_count > 0) {
      std::memcpy(rollback_buffer.data(), input, byte_count);
      std::memmove(output, input, byte_count);
    }
    const double starting_phase = audio_context.sine_phase;
    audio_context.output = output;
    audio_context.frame_count = frame_count;
    audio_context.sample_rate = sample_rate;
    audio_context.callback_failure = AudioCallbackFailure::kNone;

    PikaObjectStorage object_storage{};
    PikaObjectStorage* object_storage_pointer = nullptr;
    if (requirements.object_slot_count > 0) {
      object_storage.slots = object_slots.data();
      object_storage.capacity = requirements.object_slot_count;
      object_storage.arena = object_arena.data();
      object_storage.arena_capacity = requirements.object_bytes;
      object_storage.slot_limit = requirements.object_slot_count;
      object_storage.arena_limit =
          std::min(requirements.object_bytes, kAudioObjectArenaLimit);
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
    storage.instruction_limit = kAudioInstructionLimit;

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
    if (object_storage_pointer != nullptr) {
      pika_object_storage_release(object_storage_pointer);
    }
    audio_context.output = nullptr;
    audio_context.frame_count = 0;
    audio_context.sample_rate = 0.0;

    if (status != PIKA_STATUS_OK) {
      if (byte_count > 0) {
        std::memcpy(output, rollback_buffer.data(), byte_count);
      }
      audio_context.sine_phase = starting_phase;
      if (audio_context.callback_failure != AudioCallbackFailure::kNone) {
        return {AudioProcessStatus::kAudioCommandError,
                metrics.instruction_count,
                callbackErrorMessage(audio_context.callback_failure)};
      }
      if (metrics.instruction_count > kAudioInstructionLimit) {
        return {AudioProcessStatus::kInstructionLimit,
                metrics.instruction_count,
                "Audio script exceeded the per-block instruction limit."};
      }
      return {AudioProcessStatus::kScriptError, metrics.instruction_count,
              pika_status_name(status)};
    }

    return {AudioProcessStatus::kSucceeded, metrics.instruction_count, ""};
  }

  std::string source;
  std::string_view source_view;
  AudioBlockContext audio_context;
  PikaBindingModule math_module{};
  PikaBindingModule audio_module{};
  std::array<const PikaBindingModule*, 2> module_pointers{};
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
  std::array<float, kMaximumAudioBlockFrames> rollback_buffer{};
  std::string error;
};

PreparedAudioScript::PreparedAudioScript(std::string_view source)
    : impl_(std::make_unique<Impl>(source)) {}

PreparedAudioScript::~PreparedAudioScript() = default;
PreparedAudioScript::PreparedAudioScript(PreparedAudioScript&&) noexcept =
    default;
PreparedAudioScript& PreparedAudioScript::operator=(
    PreparedAudioScript&&) noexcept = default;

bool PreparedAudioScript::is_valid() const noexcept {
  return impl_ != nullptr && impl_->compiled != nullptr;
}

const std::string& PreparedAudioScript::error() const noexcept {
  static const std::string moved_error = "The prepared audio script was moved.";
  return impl_ == nullptr ? moved_error : impl_->error;
}

AudioProcessResult PreparedAudioScript::process(
    const float* input, float* output, std::size_t frame_count,
    double sample_rate) noexcept {
  if (impl_ == nullptr) {
    return {AudioProcessStatus::kNotPrepared, 0,
            "The audio script is not prepared."};
  }
  return impl_->execute(input, output, frame_count, sample_rate);
}

}  // namespace PikaMidi
