#include "pika_processor.hpp"

#include "pika_ids.hpp"

#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

namespace PikaMidi {
namespace {

double beatToSeconds(const MidiPlan& plan, double beat) {
  if (plan.tempo_changes.empty()) {
    return beat * 0.5;
  }
  double elapsed = 0.0;
  double previous_beat = plan.tempo_changes.front().beat;
  double tempo = plan.tempo_changes.front().beats_per_minute;
  for (std::size_t i = 1; i < plan.tempo_changes.size(); ++i) {
    const auto& change = plan.tempo_changes[i];
    if (beat <= change.beat) {
      break;
    }
    elapsed += (change.beat - previous_beat) * 60.0 / tempo;
    previous_beat = change.beat;
    tempo = change.beats_per_minute;
  }
  return elapsed + std::max(0.0, beat - previous_beat) * 60.0 / tempo;
}

}  // namespace

Processor::Processor() {
  setControllerClass(kControllerUid);
  processContextRequirements.flags =
      Steinberg::Vst::IProcessContextRequirements::kNeedProjectTimeMusic |
      Steinberg::Vst::IProcessContextRequirements::kNeedTempo |
      Steinberg::Vst::IProcessContextRequirements::kNeedTransportState;
  scheduled_events_.reserve(16384);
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
  addEventOutput(STR16("MIDI Out"), kMidiChannelCount);
  return Steinberg::kResultOk;
}

Steinberg::tresult PLUGIN_API Processor::setupProcessing(
    Steinberg::Vst::ProcessSetup& setup) {
  const auto result = AudioEffect::setupProcessing(setup);
  if (result == Steinberg::kResultOk && setup.sampleRate > 0.0) {
    sample_rate_ = setup.sampleRate;
  }
  return result;
}

Steinberg::tresult PLUGIN_API Processor::notify(
    Steinberg::Vst::IMessage* message) {
  if (message == nullptr || message->getMessageID() == nullptr) {
    return AudioEffect::notify(message);
  }
  const std::string message_id(message->getMessageID());
  if (message_id == "PikaMidiClearPlan") {
    auto update = std::make_shared<const ScriptUpdate>(
        ScriptUpdate{true, std::shared_ptr<const MidiPlan>{}});
    std::atomic_store_explicit(&pending_update_, std::move(update),
                               std::memory_order_release);
    return Steinberg::kResultOk;
  }
  if (message_id != "PikaMidiPlan") {
    return AudioEffect::notify(message);
  }

  const void* bytes = nullptr;
  Steinberg::uint32 byte_count = 0;
  if (message->getAttributes() == nullptr ||
      message->getAttributes()->getBinary("plan", bytes, byte_count) !=
          Steinberg::kResultOk ||
      (bytes == nullptr && byte_count != 0)) {
    return Steinberg::kResultFalse;
  }

  MidiPlan plan;
  std::string error;
  if (!decodeMidiPlan(bytes, byte_count, plan, error)) {
    return Steinberg::kResultFalse;
  }
  auto update = std::make_shared<const ScriptUpdate>(
      ScriptUpdate{false, std::make_shared<const MidiPlan>(std::move(plan))});
  std::atomic_store_explicit(&pending_update_, std::move(update),
                             std::memory_order_release);
  return Steinberg::kResultOk;
}

void Processor::emitEvent(Steinberg::Vst::IEventList* output,
                          const logo_midi::MidiEvent& source,
                          Steinberg::int32 offset) {
  using namespace Steinberg;
  using namespace Steinberg::Vst;
  const auto family = source.status & 0xf0;
  const auto channel = static_cast<int16>(source.status & 0x0f);

  Event event{};
  event.busIndex = 0;
  event.sampleOffset = offset;
  event.flags = 0;
  if (family == 0x90 && source.data2 > 0) {
    event.type = Event::kNoteOnEvent;
    event.noteOn.channel = channel;
    event.noteOn.pitch = source.data1;
    event.noteOn.tuning = 0.f;
    event.noteOn.velocity = static_cast<float>(source.data2) / 127.f;
    event.noteOn.length = 0;
    event.noteOn.noteId = -1;
  } else if (family == 0x80 || (family == 0x90 && source.data2 == 0)) {
    event.type = Event::kNoteOffEvent;
    event.noteOff.channel = channel;
    event.noteOff.pitch = source.data1;
    event.noteOff.velocity = 0.f;
    event.noteOff.noteId = -1;
    event.noteOff.tuning = 0.f;
  } else if (family == 0xb0 || family == 0xc0 || family == 0xe0) {
    event.type = Event::kLegacyMIDICCOutEvent;
    event.midiCCOut.channel = static_cast<int8>(channel);
    event.midiCCOut.controlNumber =
        family == 0xc0 ? kCtrlProgramChange
                       : family == 0xe0 ? kPitchBend : source.data1;
    event.midiCCOut.value =
        static_cast<int8>(family == 0xc0 ? source.data1
                                         : family == 0xe0 ? source.data1
                                                          : source.data2);
    event.midiCCOut.value2 =
        static_cast<int8>(family == 0xe0 ? source.data2 : 0);
  } else {
    return;
  }
  output->addEvent(event);
}

Steinberg::tresult Processor::flushScheduledEvents(
    Steinberg::Vst::IEventList* output) {
  std::sort(scheduled_events_.begin(), scheduled_events_.end(),
            [](const ClockScheduledEvent& left,
               const ClockScheduledEvent& right) {
              if (left.sample_offset != right.sample_offset) {
                return left.sample_offset < right.sample_offset;
              }
              return left.order < right.order;
            });
  for (const auto& scheduled : scheduled_events_) {
    emitEvent(output, *scheduled.event, scheduled.sample_offset);
  }
  scheduled_events_.clear();
  return Steinberg::kResultOk;
}

Steinberg::tresult PLUGIN_API Processor::process(
    Steinberg::Vst::ProcessData& data) {
  using namespace Steinberg::Vst;
  if (auto update = std::atomic_exchange_explicit(
          &pending_update_, std::shared_ptr<const ScriptUpdate>{},
          std::memory_order_acquire)) {
    active_plan_ = update->clear ? nullptr : update->plan;
    script_elapsed_seconds_ = 0.0;
    script_origin_pending_ = active_plan_ != nullptr;
    script_have_last_playhead_beat_ = false;
    clock_time_scheduler_.reset();
  }

  if (data.inputParameterChanges != nullptr) {
    const auto count = data.inputParameterChanges->getParameterCount();
    for (Steinberg::int32 i = 0; i < count; ++i) {
      auto* queue = data.inputParameterChanges->getParameterData(i);
      if (queue == nullptr || queue->getPointCount() == 0 ||
          (queue->getParameterId() != kDawTempoSyncId &&
           queue->getParameterId() != kWaitTimingId)) {
        continue;
      }
      Steinberg::int32 sample_offset = 0;
      ParamValue value = 0.0;
      if (queue->getPoint(queue->getPointCount() - 1, sample_offset, value) ==
          Steinberg::kResultTrue) {
        if (queue->getParameterId() == kDawTempoSyncId) {
          sync_to_daw_ = value >= 0.5;
          script_elapsed_seconds_ = 0.0;
          script_origin_pending_ = active_plan_ != nullptr;
          script_have_last_playhead_beat_ = false;
          clock_time_scheduler_.reset();
        } else {
          wait_clock_time_ = value >= 0.5;
          clock_time_scheduler_.reset();
        }
      }
    }
  }

  if (data.outputEvents == nullptr || data.numSamples <= 0 ||
      active_plan_ == nullptr || active_plan_->cycle_beats <= 0.0) {
    return Steinberg::kResultOk;
  }
  scheduled_events_.clear();

  const auto* context = data.processContext;
  if (context == nullptr ||
      (context->state & ProcessContext::kPlaying) == 0) {
    script_origin_pending_ = active_plan_ != nullptr;
    script_have_last_playhead_beat_ = false;
    clock_time_scheduler_.reset();
    return Steinberg::kResultOk;
  }
  const double sample_rate =
      context->sampleRate > 0.0 ? context->sampleRate : sample_rate_;
  if (sample_rate <= 0.0) {
    return Steinberg::kResultOk;
  }

  if (sync_to_daw_) {
    if ((context->state & ProcessContext::kProjectTimeMusicValid) == 0 ||
        (context->state & ProcessContext::kTempoValid) == 0 ||
        context->tempo <= 0.0) {
      return Steinberg::kResultOk;
    }
    const double playhead_beat = context->projectTimeMusic;
    if (wait_clock_time_ && !active_plan_->clock_segments.empty()) {
      if (!clock_time_scheduler_.schedule(
              *active_plan_, playhead_beat, context->tempo, sample_rate,
              data.numSamples, scheduled_events_)) {
        return Steinberg::kResultFalse;
      }
      script_origin_pending_ = false;
      script_last_playhead_beat_ = playhead_beat;
      script_have_last_playhead_beat_ = true;
      return flushScheduledEvents(data.outputEvents);
    }
    clock_time_scheduler_.reset();
    if (script_origin_pending_ ||
        (script_have_last_playhead_beat_ &&
         playhead_beat < script_last_playhead_beat_ - 1e-6)) {
      script_origin_beat_ = playhead_beat;
      script_origin_pending_ = false;
    }
    script_last_playhead_beat_ = playhead_beat;
    script_have_last_playhead_beat_ = true;
    const double start_beat = playhead_beat - script_origin_beat_;
    const double beats_per_sample = context->tempo / (60.0 * sample_rate);
    const double end_beat = start_beat + data.numSamples * beats_per_sample;
    const auto first_cycle = static_cast<Steinberg::int64>(
        std::max(0.0, std::floor(start_beat / active_plan_->cycle_beats) -
                          1.0));
    const auto last_cycle = static_cast<Steinberg::int64>(
        std::max(0.0, std::floor(end_beat / active_plan_->cycle_beats)));
    std::size_t order = 0;
    for (Steinberg::int64 cycle = first_cycle; cycle <= last_cycle; ++cycle) {
      const double cycle_start =
          static_cast<double>(cycle) * active_plan_->cycle_beats;
      for (const auto& event : active_plan_->events) {
        const auto event_order = order++;
        const double event_beat = cycle_start + event.beat;
        if (event_beat < start_beat || event_beat >= end_beat) {
          continue;
        }
        const auto offset = static_cast<Steinberg::int32>(
            std::floor((event_beat - start_beat) / beats_per_sample));
        if (offset >= 0 && offset < data.numSamples) {
          if (scheduled_events_.size() == scheduled_events_.capacity()) {
            scheduled_events_.clear();
            return Steinberg::kResultFalse;
          }
          scheduled_events_.push_back({offset, &event, event_order});
        }
      }
    }
    return flushScheduledEvents(data.outputEvents);
  }

  const double start_seconds = script_elapsed_seconds_;
  const double end_seconds =
      start_seconds + static_cast<double>(data.numSamples) / sample_rate;
  const double cycle_seconds =
      beatToSeconds(*active_plan_, active_plan_->cycle_beats);
  if (cycle_seconds <= 0.0) {
    return Steinberg::kResultOk;
  }
  const auto first_cycle = static_cast<Steinberg::int64>(
      std::max(0.0, std::floor(start_seconds / cycle_seconds) - 1.0));
  const auto last_cycle = static_cast<Steinberg::int64>(
      std::max(0.0, std::floor(end_seconds / cycle_seconds)));

  std::size_t order = 0;
  for (Steinberg::int64 cycle = first_cycle; cycle <= last_cycle; ++cycle) {
    const double cycle_start = static_cast<double>(cycle) * cycle_seconds;
    for (const auto& event : active_plan_->events) {
      const auto event_order = order++;
      const double event_seconds =
          cycle_start + beatToSeconds(*active_plan_, event.beat);
      if (event_seconds < start_seconds || event_seconds >= end_seconds) {
        continue;
      }
      const auto offset = static_cast<Steinberg::int32>(
          std::floor((event_seconds - start_seconds) * sample_rate));
      if (offset >= 0 && offset < data.numSamples) {
        if (scheduled_events_.size() == scheduled_events_.capacity()) {
          scheduled_events_.clear();
          return Steinberg::kResultFalse;
        }
        scheduled_events_.push_back({offset, &event, event_order});
      }
    }
  }
  const auto result = flushScheduledEvents(data.outputEvents);
  script_elapsed_seconds_ +=
      static_cast<double>(data.numSamples) / sample_rate;
  return result;
}

}  // namespace PikaMidi
