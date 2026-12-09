#pragma once

#include "logo_midi/music_engine.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace PikaMidi {

enum class MusicScriptProfile : std::uint8_t {
  PyLogoGroove,
  DelayTaps,
};

struct MidiPlan {
  struct ClockEvent {
    double position = 0.0;
    logo_midi::MidiEvent event{};
  };
  struct ClockSegment {
    double beat_length = 0.0;
    double wait_seconds = 0.0;
    std::vector<ClockEvent> beat_events;
    std::vector<ClockEvent> wait_events;
  };

  std::vector<logo_midi::MidiEvent> events;
  std::vector<logo_midi::TempoChange> tempo_changes;
  std::vector<ClockSegment> clock_segments;
  double cycle_beats = 0.0;
};

struct ScriptResult {
  MidiPlan plan;
  std::string error;
  std::uint64_t instruction_count = 0;
  bool succeeded = false;
};

class PreparedMusicScript final {
 public:
  explicit PreparedMusicScript(std::string_view source,
                               double initial_tempo = 120.0,
                               MusicScriptProfile profile =
                                   MusicScriptProfile::PyLogoGroove);
  ~PreparedMusicScript();

  PreparedMusicScript(const PreparedMusicScript&) = delete;
  PreparedMusicScript& operator=(const PreparedMusicScript&) = delete;
  PreparedMusicScript(PreparedMusicScript&&) noexcept;
  PreparedMusicScript& operator=(PreparedMusicScript&&) noexcept;

  bool is_valid() const noexcept;
  const std::string& error() const noexcept;
  ScriptResult run();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

ScriptResult compileMusicScript(std::string_view source,
                                double initial_tempo = 120.0,
                                MusicScriptProfile profile =
                                    MusicScriptProfile::PyLogoGroove);
std::vector<std::uint8_t> encodeMidiPlan(const MidiPlan& plan);
bool decodeMidiPlan(const void* bytes, std::size_t byte_count, MidiPlan& plan,
                    std::string& error);

}  // namespace PikaMidi
