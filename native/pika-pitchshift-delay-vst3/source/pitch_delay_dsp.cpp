#include "pitch_delay_dsp.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace PyShiftDelay {
namespace {

constexpr double kMinimumTempo = 20.0;
constexpr double kMaximumTempo = 400.0;

double clampFinite(double value, double minimum, double maximum,
                   double fallback) noexcept {
  if (!std::isfinite(value)) {
    return fallback;
  }
  return std::clamp(value, minimum, maximum);
}

}  // namespace

bool PitchDelayDsp::prepare(double sample_rate) noexcept {
  if (!std::isfinite(sample_rate) || sample_rate < 8000.0 ||
      sample_rate > 384000.0) {
    return false;
  }

  const auto capacity = static_cast<std::size_t>(
      std::ceil(sample_rate * kMaximumDelaySeconds) + 8.0);
  try {
    for (auto& line : delay_lines_) {
      line.assign(capacity, 0.0F);
    }
  } catch (...) {
    delay_lines_[0].clear();
    delay_lines_[1].clear();
    delay_capacity_ = 0;
    sample_rate_ = 0.0;
    return false;
  }

  sample_rate_ = sample_rate;
  delay_capacity_ = capacity;
  reset();
  return true;
}

void PitchDelayDsp::reset() noexcept {
  write_index_ = 0;
  for (auto& phases : phases_) {
    phases.fill(0.0);
  }
  for (auto& line : delay_lines_) {
    std::fill(line.begin(), line.end(), 0.0F);
  }
}

void PitchDelayDsp::setPlan(const DelayPlan& plan) noexcept {
  plan_ = plan;
  plan_.tap_count =
      static_cast<std::uint8_t>(std::min<std::size_t>(
          plan_.tap_count, kMaximumDelayTaps));
  for (auto& phases : phases_) {
    phases.fill(0.0);
  }
}

float PitchDelayDsp::readInterpolated(std::size_t channel,
                                      double delay_frames) const noexcept {
  if (delay_capacity_ == 0 || channel >= delay_lines_.size()) {
    return 0.0F;
  }
  const double bounded_delay = std::clamp(
      delay_frames, 1.0, static_cast<double>(delay_capacity_ - 2));
  double position = static_cast<double>(write_index_) - bounded_delay;
  if (position < 0.0) {
    position += static_cast<double>(delay_capacity_);
  }

  const auto first = static_cast<std::size_t>(position);
  const auto second = first + 1 == delay_capacity_ ? 0 : first + 1;
  const double fraction = position - static_cast<double>(first);
  const auto& line = delay_lines_[channel];
  return static_cast<float>(static_cast<double>(line[first]) +
                            (static_cast<double>(line[second]) -
                             static_cast<double>(line[first])) *
                                fraction);
}

float PitchDelayDsp::readTap(std::size_t channel, std::size_t tap_index,
                             double base_delay_frames,
                             double pitch_ratio) noexcept {
  const double grain_frames =
      std::max(64.0, sample_rate_ * kMaximumGrainSeconds);
  const double phase = phases_[channel][tap_index];
  double second_phase = phase + 0.5;
  if (second_phase >= 1.0) {
    second_phase -= 1.0;
  }

  const double modulation = (1.0 - pitch_ratio) * grain_frames;
  const double center_offset = std::abs(modulation) * 0.5;
  const double first_delay =
      base_delay_frames + center_offset + modulation * (phase - 0.5);
  const double second_delay = base_delay_frames + center_offset +
                              modulation * (second_phase - 0.5);
  const double first_weight =
      phase < 0.5 ? phase * 2.0 : (1.0 - phase) * 2.0;
  const double second_weight = 1.0 - first_weight;

  const float first_sample = readInterpolated(channel, first_delay);
  const float second_sample = readInterpolated(channel, second_delay);

  double next_phase = phase + 1.0 / grain_frames;
  if (next_phase >= 1.0) {
    next_phase -= 1.0;
  }
  phases_[channel][tap_index] = next_phase;
  return static_cast<float>(first_sample * first_weight +
                            second_sample * second_weight);
}

void PitchDelayDsp::process(const float* const* inputs, float* const* outputs,
                           std::size_t channel_count,
                           std::size_t frame_count, double host_tempo,
                           double internal_tempo, bool use_host_tempo,
                           float wet, PitchMode pitch_mode) noexcept {
  if (outputs == nullptr || channel_count == 0 || delay_capacity_ == 0 ||
      sample_rate_ <= 0.0) {
    return;
  }
  const auto channels = std::min<std::size_t>(channel_count, 2);
  if (plan_.tap_count == 0) {
    for (std::size_t channel = 0; channel < channels; ++channel) {
      if (outputs[channel] == nullptr) {
        continue;
      }
      if (inputs == nullptr || inputs[channel] == nullptr) {
        std::fill(outputs[channel], outputs[channel] + frame_count, 0.0F);
      } else {
        std::copy_n(inputs[channel], frame_count, outputs[channel]);
      }
    }
    return;
  }
  const double fallback_tempo =
      clampFinite(internal_tempo, kMinimumTempo, kMaximumTempo, 120.0);
  const double selected_host_tempo =
      clampFinite(host_tempo, kMinimumTempo, kMaximumTempo, fallback_tempo);
  const double tempo =
      use_host_tempo ? selected_host_tempo : fallback_tempo;
  const double wet_mix = clampFinite(wet, 0.0, 1.0, 0.5);

  std::array<double, kMaximumDelayTaps> delay_frames{};
  std::array<double, kMaximumDelayTaps> pitch_ratios{};
  std::array<double, kMaximumDelayTaps> feedback{};
  std::array<double, kMaximumDelayTaps> levels{};
  double feedback_sum = 0.0;
  for (std::size_t tap_index = 0; tap_index < plan_.tap_count; ++tap_index) {
    const auto& tap = plan_.taps[tap_index];
    const double semitones =
        clampFinite(tap.semitones, -kMaximumPitchSemitones,
                    kMaximumPitchSemitones, 0.0);
    const double ratio = std::pow(2.0, semitones / 12.0);
    double seconds = tap.time_unit == TimeUnit::Beats
                         ? clampFinite(tap.time, 1.0 / 64.0,
                                       kMaximumTapBeats, 0.5) *
                               60.0 / tempo
                         : clampFinite(tap.time, 10.0,
                                       kMaximumTapMilliseconds, 250.0) /
                               1000.0;
    if (pitch_mode == PitchMode::Tape) {
      seconds /= ratio;
    }
    const double maximum_seconds =
        std::min(kMaximumDelaySeconds - 0.11,
                 static_cast<double>(delay_capacity_ - 2) / sample_rate_);
    seconds = std::clamp(seconds, 1.0 / sample_rate_, maximum_seconds);
    delay_frames[tap_index] = seconds * sample_rate_;
    pitch_ratios[tap_index] = ratio;
    feedback[tap_index] =
        clampFinite(tap.feedback, 0.0, 0.95, 0.0);
    levels[tap_index] = clampFinite(tap.level, 0.0, 2.0, 1.0);
    feedback_sum += feedback[tap_index];
  }
  const double feedback_scale =
      feedback_sum > 0.95 ? 0.95 / feedback_sum : 1.0;

  for (std::size_t frame = 0; frame < frame_count; ++frame) {
    double wet_sample = 0.0;
    double feedback_sample = 0.0;
    for (std::size_t channel = 0; channel < channels; ++channel) {
      if (outputs[channel] == nullptr) {
        continue;
      }
      const float dry =
          inputs != nullptr && inputs[channel] != nullptr
              ? inputs[channel][frame]
              : 0.0F;
      wet_sample = 0.0;
      feedback_sample = 0.0;
      for (std::size_t tap_index = 0; tap_index < plan_.tap_count;
           ++tap_index) {
        const double phase_delay = delay_frames[tap_index];
        const float delayed =
            readTap(channel, tap_index, phase_delay,
                    pitch_ratios[tap_index]);
        wet_sample += delayed * levels[tap_index];
        feedback_sample += delayed * feedback[tap_index];
      }
      outputs[channel][frame] =
          static_cast<float>(dry * (1.0 - wet_mix) + wet_sample * wet_mix);
      delay_lines_[channel][write_index_] =
          static_cast<float>(dry + feedback_sample * feedback_scale);
    }
    if (channels == 1 && delay_lines_.size() > 1) {
      delay_lines_[1][write_index_] = 0.0F;
    }
    ++write_index_;
    if (write_index_ == delay_capacity_) {
      write_index_ = 0;
    }
  }
}

}  // namespace PyShiftDelay
