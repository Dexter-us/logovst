#pragma once

#include "pitch_delay_dsp.hpp"

#include "pluginterfaces/vst/ivstmessage.h"
#include "public.sdk/source/vst/vstaudioeffect.h"

#include <array>
#include <atomic>
#include <cstdint>

namespace PyShiftDelay {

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
  enum class PlanSlotState : std::uint8_t {
    Free,
    Writing,
    Ready,
    Reading,
  };

  struct PlanSlot {
    std::atomic<PlanSlotState> state{PlanSlotState::Free};
    DelayPlan plan{};
  };

  bool publishPlan(const DelayPlan& plan) noexcept;
  void consumePlan() noexcept;
  void readParameters(Steinberg::Vst::ProcessData& data) noexcept;

  std::array<PlanSlot, 3> plan_slots_{};
  DelayPlan active_plan_{};
  PitchDelayDsp dsp_;
  double sample_rate_ = 44100.0;
  double internal_tempo_ = 120.0;
  float wet_mix_ = 0.5F;
  bool use_host_tempo_ = true;
  PitchMode pitch_mode_ = PitchMode::Independent;
};

}  // namespace PyShiftDelay
