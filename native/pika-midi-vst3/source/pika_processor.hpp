#pragma once

#include "pika_music_runtime.hpp"
#include "pika_clock_scheduler.hpp"

#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <atomic>
#include <cstddef>
#include <memory>
#include <vector>

namespace PikaMidi {

class Processor final : public Steinberg::Vst::AudioEffect {
 public:
  Processor();

  static Steinberg::FUnknown* createInstance(void*);
  Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown* context)
      SMTG_OVERRIDE;
  Steinberg::tresult PLUGIN_API setupProcessing(
      Steinberg::Vst::ProcessSetup& setup) SMTG_OVERRIDE;
  Steinberg::tresult PLUGIN_API process(
      Steinberg::Vst::ProcessData& data) SMTG_OVERRIDE;
  Steinberg::tresult PLUGIN_API notify(
      Steinberg::Vst::IMessage* message) SMTG_OVERRIDE;

 private:
  struct ScriptUpdate {
    bool clear = false;
    std::shared_ptr<const MidiPlan> plan;
  };
  Steinberg::tresult flushScheduledEvents(Steinberg::Vst::IEventList* output);
  void emitEvent(Steinberg::Vst::IEventList* output,
                 const logo_midi::MidiEvent& source, Steinberg::int32 offset);

  std::shared_ptr<const MidiPlan> active_plan_;
  std::shared_ptr<const ScriptUpdate> pending_update_;
  double sample_rate_ = 44100.0;
  double script_elapsed_seconds_ = 0.0;
  double script_origin_beat_ = 0.0;
  double script_last_playhead_beat_ = 0.0;
  bool sync_to_daw_ = false;
  bool wait_clock_time_ = false;
  bool script_origin_pending_ = false;
  bool script_have_last_playhead_beat_ = false;
  Steinberg::int64 fallback_samples_ = 0;
  std::vector<ClockScheduledEvent> scheduled_events_;
  ClockTimeScheduler clock_time_scheduler_;
};

}  // namespace PikaMidi
