#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace PyShiftDelay {

constexpr std::size_t kMaximumDelayTaps = 16;
constexpr double kMaximumTapMilliseconds = 4000.0;
constexpr double kMaximumTapBeats = 4.0;
constexpr double kMaximumPitchSemitones = 12.0;

enum class TimeUnit : std::uint8_t {
  Milliseconds,
  Beats,
};

enum class PitchMode : std::uint8_t {
  Independent,
  Tape,
};

struct DelayTap {
  double time = 0.0;
  TimeUnit time_unit = TimeUnit::Milliseconds;
  double semitones = 0.0;
  double feedback = 0.0;
  double level = 1.0;
};

struct DelayPlan {
  std::array<DelayTap, kMaximumDelayTaps> taps{};
  std::uint8_t tap_count = 0;
};

struct ScriptCompileResult {
  DelayPlan plan{};
  std::string error;

  bool succeeded() const noexcept { return error.empty() && plan.tap_count > 0; }
};

ScriptCompileResult compileScript(std::string_view source,
                                  double initial_tempo = 120.0);

}  // namespace PyShiftDelay
