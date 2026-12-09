#pragma once

#include "pitch_delay_plan.hpp"

#include <array>
#include <cstddef>
#include <vector>

namespace PyShiftDelay {

class PitchDelayDsp {
 public:
  bool prepare(double sample_rate) noexcept;
  void reset() noexcept;
  void setPlan(const DelayPlan& plan) noexcept;

  void process(const float* const* inputs, float* const* outputs,
               std::size_t channel_count, std::size_t frame_count,
               double host_tempo, double internal_tempo, bool use_host_tempo,
               float wet, PitchMode pitch_mode) noexcept;

  double sampleRate() const noexcept { return sample_rate_; }
  std::size_t delayCapacity() const noexcept { return delay_capacity_; }

 private:
  float readInterpolated(std::size_t channel, double delay_frames) const noexcept;
  float readTap(std::size_t channel, std::size_t tap_index,
                double base_delay_frames, double pitch_ratio) noexcept;

  static constexpr double kMaximumDelaySeconds = 12.25;
  static constexpr double kMaximumGrainSeconds = 0.1;

  std::array<std::vector<float>, 2> delay_lines_{};
  std::array<std::array<double, kMaximumDelayTaps>, 2> phases_{};
  DelayPlan plan_{};
  double sample_rate_ = 0.0;
  std::size_t delay_capacity_ = 0;
  std::size_t write_index_ = 0;
};

}  // namespace PyShiftDelay
