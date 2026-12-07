#pragma once

#include "logo_midi/music_api.hpp"

#include <cstdint>
#include <filesystem>
#include <cstddef>
#include <vector>

namespace logo_midi {

struct MidiEvent {
  double beat = 0.0;
  std::uint8_t status = 0;
  std::uint8_t data1 = 0;
  std::uint8_t data2 = 0;
};

struct TempoChange {
  double beat = 0.0;
  double beats_per_minute = 120.0;
};

class MusicEngine final : public MusicCommandSink {
 public:
  static constexpr std::uint16_t kTicksPerBeat = 480;

  void note(int pitch, double duration) override;
  void chord(const std::vector<int>& pitches, double duration);
  void chord(const int* pitches, int count, double duration) override;
  void steal(double beats) override;
  void extend(double beats) override;
  void anticipate(double beats) override;
  void rest(double duration) override;
  void wait(double logo_ticks);
  void control_change(int controller, int value) override;
  void program_change(int program) override;
  void pitch_bend(int value) override;
  void slide(int start_pitch, int end_pitch, double duration) override;

  void set_velocity(int value) override;
  void set_channel(int one_based_channel) override;
  void set_gate(double proportion) override;
  void set_tempo(double beats_per_minute) override;
  void set_ratchet(double subdivision_density, RatchetMode mode) override;
  void set_swing(double first_eighth_percent) override;

  double beat_position() const noexcept { return beat_position_; }
  double tempo() const noexcept { return tempo_bpm_; }
  int velocity() const noexcept { return velocity_; }
  int channel() const noexcept { return channel_; }
  double gate() const noexcept { return gate_; }
  const std::vector<MidiEvent>& events() const noexcept { return events_; }
  const std::vector<TempoChange>& tempo_changes() const noexcept {
    return tempo_changes_;
  }
  void sort_events();

  void write_midi_file(const std::filesystem::path& path) const;

 private:
  struct RatchetSchedule {
    int hit_count = 1;
    double spacing = 0.0;
  };
  struct SwingChange {
    double beat = 0.0;
    double first_eighth_ratio = 0.5;
  };

  static void require_range(int value, int minimum, int maximum,
                            const char* label);
  static void require_duration(double duration);
  RatchetSchedule consume_ratchet(double duration);
  double swung_beat(double beat) const;
  void add_event(double beat, std::uint8_t message, int data1, int data2);
  void advance(double duration);

  std::vector<MidiEvent> events_;
  std::vector<TempoChange> tempo_changes_{{0.0, 120.0}};
  std::vector<SwingChange> swing_changes_{{0.0, 0.5}};
  double beat_position_ = 0.0;
  double tempo_bpm_ = 120.0;
  double gate_ = 0.8;
  double pending_anticipation_ = 0.0;
  double pending_ratchet_density_ = 1.0;
  RatchetMode pending_ratchet_mode_ = RatchetMode::kAddFractionalHit;
  bool ratchet_pending_ = false;
  bool swing_applied_ = false;
  int velocity_ = 96;
  int channel_ = 0;
  std::vector<std::size_t> last_note_off_events_;
  std::vector<std::size_t> last_pitch_bend_reset_events_;
};

}  // namespace logo_midi
