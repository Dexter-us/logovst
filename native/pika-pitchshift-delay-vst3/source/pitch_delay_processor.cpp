#include "pitch_delay_processor.hpp"

#include "pitch_delay_ids.hpp"

#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace PyShiftDelay {
namespace {

bool validPlan(const DelayPlan& plan) noexcept {
  if (plan.tap_count > kMaximumDelayTaps) {
    return false;
  }
  for (std::size_t index = 0; index < plan.tap_count; ++index) {
    const auto& tap = plan.taps[index];
    if (!std::isfinite(tap.time) || !std::isfinite(tap.semitones) ||
        !std::isfinite(tap.feedback) || !std::isfinite(tap.level) ||
        (tap.time_unit != TimeUnit::Milliseconds &&
         tap.time_unit != TimeUnit::Beats) ||
        tap.time < (tap.time_unit == TimeUnit::Beats ? 1.0 / 64.0 : 10.0) ||
        tap.time > (tap.time_unit == TimeUnit::Beats
                        ? kMaximumTapBeats
                        : kMaximumTapMilliseconds) ||
        std::abs(tap.semitones) > kMaximumPitchSemitones ||
        tap.feedback < 0.0 || tap.feedback > 0.95 || tap.level < 0.0 ||
        tap.level > 2.0) {
      return false;
    }
  }
  return true;
}

}  // namespace

Processor::Processor() {
  setControllerClass(kControllerUid);
  processContextRequirements.flags =
      Steinberg::Vst::IProcessContextRequirements::kNeedTempo;
}

Steinberg::FUnknown* Processor::createInstance(void*) {
  return static_cast<Steinberg::Vst::IAudioProcessor*>(new Processor);
}

Steinberg::tresult PLUGIN_API Processor::initialize(
    Steinberg::FUnknown* context) {
  const auto result = AudioEffect::initialize(context);
  if (result != Steinberg::kResultOk) {
    return result;
  }
  addAudioInput(STR16("Stereo In"), Steinberg::Vst::SpeakerArr::kStereo);
  addAudioOutput(STR16("Stereo Out"), Steinberg::Vst::SpeakerArr::kStereo);
  return Steinberg::kResultOk;
}

Steinberg::tresult PLUGIN_API Processor::setupProcessing(
    Steinberg::Vst::ProcessSetup& setup) {
  const auto result = AudioEffect::setupProcessing(setup);
  if (result != Steinberg::kResultOk || setup.sampleRate <= 0.0) {
    return result;
  }
  if (!dsp_.prepare(setup.sampleRate)) {
    return Steinberg::kResultFalse;
  }
  sample_rate_ = setup.sampleRate;
  dsp_.setPlan(active_plan_);
  return Steinberg::kResultOk;
}

bool Processor::publishPlan(const DelayPlan& plan) noexcept {
  for (auto& slot : plan_slots_) {
    auto expected = PlanSlotState::Free;
    if (slot.state.compare_exchange_strong(expected, PlanSlotState::Writing,
                                           std::memory_order_acquire,
                                           std::memory_order_relaxed)) {
      slot.plan = plan;
      slot.state.store(PlanSlotState::Ready, std::memory_order_release);
      return true;
    }
  }
  return false;
}

void Processor::consumePlan() noexcept {
  for (auto& slot : plan_slots_) {
    auto expected = PlanSlotState::Ready;
    if (!slot.state.compare_exchange_strong(expected, PlanSlotState::Reading,
                                            std::memory_order_acquire,
                                            std::memory_order_relaxed)) {
      continue;
    }
    active_plan_ = slot.plan;
    slot.state.store(PlanSlotState::Free, std::memory_order_release);
    dsp_.setPlan(active_plan_);
    return;
  }
}

void Processor::readParameters(Steinberg::Vst::ProcessData& data) noexcept {
  if (data.inputParameterChanges == nullptr) {
    return;
  }
  const auto count = data.inputParameterChanges->getParameterCount();
  for (Steinberg::int32 index = 0; index < count; ++index) {
    auto* queue = data.inputParameterChanges->getParameterData(index);
    if (queue == nullptr || queue->getPointCount() <= 0) {
      continue;
    }
    Steinberg::int32 sample_offset = 0;
    Steinberg::Vst::ParamValue value = 0.0;
    if (queue->getPoint(queue->getPointCount() - 1, sample_offset, value) !=
        Steinberg::kResultOk) {
      continue;
    }
    value = std::clamp(value, 0.0, 1.0);
    switch (queue->getParameterId()) {
      case kPitchModeId:
        pitch_mode_ = value >= 0.5 ? PitchMode::Tape
                                   : PitchMode::Independent;
        break;
      case kTempoSourceId:
        use_host_tempo_ = value < 0.5;
        break;
      case kInternalTempoId:
        internal_tempo_ = 30.0 + value * (300.0 - 30.0);
        break;
      case kWetMixId:
        wet_mix_ = static_cast<float>(value);
        break;
      default:
        break;
    }
  }
}

Steinberg::tresult PLUGIN_API Processor::notify(
    Steinberg::Vst::IMessage* message) {
  if (message == nullptr || message->getMessageID() == nullptr) {
    return AudioEffect::notify(message);
  }
  const auto* message_id = message->getMessageID();
  if (std::strcmp(message_id, "PyShiftDelayClear") == 0) {
    return publishPlan(DelayPlan{}) ? Steinberg::kResultOk
                                    : Steinberg::kResultFalse;
  }
  if (std::strcmp(message_id, "PyShiftDelayPlan") != 0) {
    return AudioEffect::notify(message);
  }

  const void* bytes = nullptr;
  Steinberg::uint32 byte_count = 0;
  if (message->getAttributes() == nullptr ||
      message->getAttributes()->getBinary("plan", bytes, byte_count) !=
          Steinberg::kResultOk ||
      bytes == nullptr || byte_count != sizeof(DelayPlan)) {
    return Steinberg::kResultFalse;
  }
  DelayPlan plan{};
  std::memcpy(&plan, bytes, sizeof(plan));
  if (!validPlan(plan)) {
    return Steinberg::kResultFalse;
  }
  return publishPlan(plan) ? Steinberg::kResultOk : Steinberg::kResultFalse;
}

Steinberg::tresult PLUGIN_API Processor::process(
    Steinberg::Vst::ProcessData& data) {
  using namespace Steinberg::Vst;
  consumePlan();
  readParameters(data);

  if (data.numSamples <= 0 || data.numOutputs <= 0 ||
      data.outputs == nullptr) {
    return Steinberg::kResultOk;
  }

  auto& output_bus = data.outputs[0];
  const auto output_channels =
      std::max<Steinberg::int32>(0, output_bus.numChannels);
  const auto channels = std::min<Steinberg::int32>(output_channels, 2);
  if (channels == 0 || output_bus.channelBuffers32 == nullptr) {
    return Steinberg::kResultOk;
  }

  const AudioBusBuffers* input_bus =
      data.numInputs > 0 && data.inputs != nullptr ? &data.inputs[0] : nullptr;
  const auto input_channels =
      input_bus == nullptr
          ? 0
          : std::max<Steinberg::int32>(0, input_bus->numChannels);
  std::array<const float*, 2> inputs{};
  std::array<float*, 2> outputs{};
  for (Steinberg::int32 channel = 0; channel < channels; ++channel) {
    outputs[static_cast<std::size_t>(channel)] =
        output_bus.channelBuffers32[channel];
    if (input_bus != nullptr && input_bus->channelBuffers32 != nullptr &&
        channel < input_channels) {
      inputs[static_cast<std::size_t>(channel)] =
          input_bus->channelBuffers32[channel];
    }
  }

  double host_tempo = internal_tempo_;
  if (data.processContext != nullptr &&
      (data.processContext->state & ProcessContext::kTempoValid) != 0 &&
      data.processContext->tempo > 0.0 &&
      std::isfinite(data.processContext->tempo)) {
    host_tempo = data.processContext->tempo;
  }
  dsp_.process(inputs.data(), outputs.data(),
               static_cast<std::size_t>(channels),
               static_cast<std::size_t>(data.numSamples), host_tempo,
               internal_tempo_, use_host_tempo_, wet_mix_, pitch_mode_);

  for (Steinberg::int32 channel = channels; channel < output_channels;
       ++channel) {
    if (output_bus.channelBuffers32[channel] != nullptr) {
      std::fill_n(output_bus.channelBuffers32[channel], data.numSamples, 0.0F);
    }
  }
  return Steinberg::kResultOk;
}

}  // namespace PyShiftDelay
