#include "logo_midi/music_engine.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace logo_midi {
namespace {

void write_u16(std::ostream& output, std::uint16_t value) {
  output.put(static_cast<char>((value >> 8) & 0xff));
  output.put(static_cast<char>(value & 0xff));
}

void write_u32(std::ostream& output, std::uint32_t value) {
  output.put(static_cast<char>((value >> 24) & 0xff));
  output.put(static_cast<char>((value >> 16) & 0xff));
  output.put(static_cast<char>((value >> 8) & 0xff));
  output.put(static_cast<char>(value & 0xff));
}

void write_fourcc(std::ostream& output, const char* value) {
  output.write(value, 4);
}

void append_variable_length(std::vector<std::uint8_t>& bytes,
                            std::uint32_t value) {
  std::uint8_t buffer[4];
  std::size_t count = 0;
  buffer[count++] = static_cast<std::uint8_t>(value & 0x7f);
  while ((value >>= 7) != 0) {
    buffer[count++] = static_cast<std::uint8_t>((value & 0x7f) | 0x80);
  }
  while (count > 0) {
    bytes.push_back(buffer[--count]);
  }
}

std::uint32_t beat_to_tick(double beat) {
  const double ticks = beat * MusicEngine::kTicksPerBeat;
  if (ticks > static_cast<double>(std::numeric_limits<std::uint32_t>::max())) {
    throw std::overflow_error("MIDI event is too far into the future.");
  }
  return static_cast<std::uint32_t>(std::llround(ticks));
}

double apply_swing(double beat, double first_eighth_ratio) {
  const double whole_beats = std::floor(beat);
  const double eighth_position = beat - whole_beats;
  if (eighth_position <= 0.5) {
    return whole_beats + eighth_position * first_eighth_ratio * 2.0;
  }
  return whole_beats + first_eighth_ratio +
         (eighth_position - 0.5) * (1.0 - first_eighth_ratio) * 2.0;
}

}  // namespace

double MusicEngine::swung_beat(double beat) const {
  const auto next_swing = std::upper_bound(
      swing_changes_.begin(), swing_changes_.end(), beat,
      [](double event_beat, const SwingChange& change) {
        return event_beat < change.beat;
      });
  const auto& swing = next_swing == swing_changes_.begin()
                          ? swing_changes_.front()
                          : *std::prev(next_swing);
  return apply_swing(beat, swing.first_eighth_ratio);
}

void MusicEngine::require_range(int value, int minimum, int maximum,
                                const char* label) {
  if (value < minimum || value > maximum) {
    throw std::invalid_argument(std::string(label) + " must be between " +
                                std::to_string(minimum) + " and " +
                                std::to_string(maximum) + ".");
  }
}

void MusicEngine::require_duration(double duration) {
  if (!std::isfinite(duration) || duration <= 0.0) {
    throw std::invalid_argument("Duration must be a finite number greater than zero.");
  }
}

void MusicEngine::add_event(double beat, std::uint8_t message, int data1,
                            int data2) {
  events_.push_back(
      {beat, static_cast<std::uint8_t>(message | channel_),
       static_cast<std::uint8_t>(data1), static_cast<std::uint8_t>(data2)});
}

void MusicEngine::advance(double duration) {
  beat_position_ += duration;
  if (!std::isfinite(beat_position_)) {
    throw std::overflow_error("Musical timeline exceeded its supported range.");
  }
}

MusicEngine::RatchetSchedule MusicEngine::consume_ratchet(double duration) {
  if (!ratchet_pending_) {
    return {1, duration};
  }

  const double density = pending_ratchet_density_;
  const double hit_count =
      pending_ratchet_mode_ == RatchetMode::kAddFractionalHit
          ? std::ceil(density)
          : std::floor(density);
  ratchet_pending_ = false;
  pending_ratchet_density_ = 1.0;

  const double spacing = duration / density;
  if (!std::isfinite(spacing) || spacing <= 0.0) {
    throw std::invalid_argument(
        "Ratchet spacing must be a finite duration greater than zero.");
  }
  return {static_cast<int>(hit_count), spacing};
}

void MusicEngine::note(int pitch, double duration) {
  require_range(pitch, 0, 127, "Pitch");
  require_duration(duration);
  const double onset = beat_position_ - pending_anticipation_;
  if (onset < 0.0) {
    throw std::invalid_argument(
        "ANTICIPATE cannot move a note before the start of the timeline.");
  }
  const auto ratchet = consume_ratchet(duration);
  const double end = onset + duration;
  last_note_off_events_.clear();
  last_pitch_bend_reset_events_.clear();
  for (int hit = 0; hit < ratchet.hit_count; ++hit) {
    const double hit_onset = onset + static_cast<double>(hit) * ratchet.spacing;
    if (hit_onset >= end) break;
    add_event(hit_onset, 0x90, pitch, velocity_);
    add_event(std::min(hit_onset + ratchet.spacing * gate_, end), 0x80, pitch,
              0);
    last_note_off_events_.push_back(events_.size() - 1);
  }
  pending_anticipation_ = 0.0;
  advance(duration);
}

void MusicEngine::chord(const std::vector<int>& pitches, double duration) {
  if (pitches.empty()) {
    throw std::invalid_argument("A chord must contain at least one pitch.");
  }
  require_duration(duration);
  for (const int pitch : pitches) {
    require_range(pitch, 0, 127, "Pitch");
  }
  const double onset = beat_position_ - pending_anticipation_;
  if (onset < 0.0) {
    throw std::invalid_argument(
        "ANTICIPATE cannot move a chord before the start of the timeline.");
  }
  const auto ratchet = consume_ratchet(duration);
  const double end = onset + duration;
  last_note_off_events_.clear();
  last_pitch_bend_reset_events_.clear();
  for (int hit = 0; hit < ratchet.hit_count; ++hit) {
    const double hit_onset = onset + static_cast<double>(hit) * ratchet.spacing;
    if (hit_onset >= end) break;
    for (const int pitch : pitches) {
      add_event(hit_onset, 0x90, pitch, velocity_);
    }
    const double release = std::min(hit_onset + ratchet.spacing * gate_, end);
    for (const int pitch : pitches) {
      add_event(release, 0x80, pitch, 0);
      last_note_off_events_.push_back(events_.size() - 1);
    }
  }
  pending_anticipation_ = 0.0;
  advance(duration);
}

void MusicEngine::chord(const int* pitches, int count, double duration) {
  if (pitches == nullptr || count <= 0) {
    throw std::invalid_argument("A chord must contain at least one pitch.");
  }
  chord(std::vector<int>(pitches, pitches + count), duration);
}

void MusicEngine::rest(double duration) {
  require_duration(duration);
  advance(duration);
}

void MusicEngine::steal(double beats) {
  require_duration(beats);
  if (last_note_off_events_.empty()) {
    throw std::invalid_argument("STEAL must follow a NOTE or CHORD.");
  }
  for (const auto index : last_note_off_events_) {
    events_.at(index).beat += beats;
    if (!std::isfinite(events_.at(index).beat)) {
      throw std::overflow_error("Note duration exceeded the supported range.");
    }
  }
  for (const auto index : last_pitch_bend_reset_events_) {
    events_.at(index).beat += beats;
    if (!std::isfinite(events_.at(index).beat)) {
      throw std::overflow_error("Pitch-bend reset exceeded the supported range.");
    }
  }
}

void MusicEngine::extend(double beats) {
  require_duration(beats);
  if (last_note_off_events_.empty()) {
    throw std::invalid_argument("EXTEND must follow a NOTE or CHORD.");
  }
  if (!std::isfinite(beat_position_ + beats)) {
    throw std::overflow_error("Musical timeline exceeded its supported range.");
  }
  steal(beats);
  advance(beats);
}

void MusicEngine::anticipate(double beats) {
  require_duration(beats);
  if (beats > beat_position_) {
    throw std::invalid_argument(
        "ANTICIPATE cannot move a note before the start of the timeline.");
  }
  pending_anticipation_ = beats;
}

void MusicEngine::sort_events() {
  if (!swing_applied_) {
    for (auto& event : events_) {
      event.beat = swung_beat(event.beat);
    }
    swing_applied_ = true;
  }

  const auto priority = [](const MidiEvent& event) {
    const auto family = event.status & 0xf0;
    return family == 0x80 || (family == 0x90 && event.data2 == 0) ? 0 : 1;
  };
  std::stable_sort(events_.begin(), events_.end(),
                   [&priority](const MidiEvent& left, const MidiEvent& right) {
                     if (left.beat != right.beat) {
                       return left.beat < right.beat;
                     }
                     return priority(left) < priority(right);
                   });
}

void MusicEngine::wait(double logo_ticks) {
  if (!std::isfinite(logo_ticks) || logo_ticks < 0.0) {
    throw std::invalid_argument(
        "WAIT duration must be a finite, nonnegative number of ticks.");
  }
  if (logo_ticks == 0.0) {
    return;
  }

  // FMSLogo WAIT units are 1/60 second. Convert the wall-clock duration to
  // quarter-note beats at the current tempo so it remains timed in the MIDI.
  const double wait_seconds = logo_ticks / 60.0;
  const double wait_beats = wait_seconds * tempo_bpm_ / 60.0;
  advance(wait_beats);
}

void MusicEngine::control_change(int controller, int value) {
  require_range(controller, 0, 127, "Controller");
  require_range(value, 0, 127, "Control value");
  add_event(beat_position_, 0xb0, controller, value);
}

void MusicEngine::program_change(int program) {
  require_range(program, 0, 127, "Program");
  add_event(beat_position_, 0xc0, program, 0);
}

void MusicEngine::pitch_bend(int value) {
  require_range(value, 0, 16383, "Pitch bend");
  add_event(beat_position_, 0xe0, value & 0x7f, (value >> 7) & 0x7f);
}

void MusicEngine::slide(int start_pitch, int end_pitch, double duration) {
  require_range(start_pitch, 0, 127, "Slide start pitch");
  require_range(end_pitch, 0, 127, "Slide end pitch");
  require_duration(duration);
  if (ratchet_pending_) {
    throw std::invalid_argument("RATCHET cannot be combined with SLIDE.");
  }

  const double onset = beat_position_ - pending_anticipation_;
  if (onset < 0.0) {
    throw std::invalid_argument(
        "ANTICIPATE cannot move a slide before the start of the timeline.");
  }
  const double sounding_duration = duration * gate_;
  const double release = onset + sounding_duration;
  const double end = onset + duration;
  if (!std::isfinite(release) || !std::isfinite(end)) {
    throw std::overflow_error("Slide duration exceeded the supported range.");
  }

  last_note_off_events_.clear();
  last_pitch_bend_reset_events_.clear();
  pending_anticipation_ = 0.0;

  // A MIDI pitch wheel is channel-wide. Center it before the note, then ramp
  // at 48 points per beat (about 10 ms per point at 120 BPM).
  add_event(onset, 0xe0, 0, 64);
  add_event(onset, 0x90, start_pitch, velocity_);

  if (start_pitch != end_pitch) {
    constexpr double kSlideStepsPerBeat = 48.0;
    constexpr int kMaximumSlideSteps = 4096;
    const double requested_steps =
        std::ceil(sounding_duration * kSlideStepsPerBeat);
    const int steps =
        requested_steps >= kMaximumSlideSteps
            ? kMaximumSlideSteps
            : std::max(1, static_cast<int>(requested_steps));
    const int target_bend = end_pitch > start_pitch ? 16383 : 0;
    const double final_bend_beat =
        std::max(onset, release - 1.0 / kTicksPerBeat);

    for (int step = 1; step <= steps; ++step) {
      const double progress = static_cast<double>(step) / steps;
      const int bend = static_cast<int>(std::lround(
          8192.0 + (target_bend - 8192.0) * progress));
      const double bend_beat =
          step == steps ? final_bend_beat : onset + sounding_duration * progress;
      add_event(bend_beat, 0xe0, bend & 0x7f, (bend >> 7) & 0x7f);
    }
  }

  add_event(release, 0x80, start_pitch, 0);
  last_note_off_events_.push_back(events_.size() - 1);
  add_event(end, 0xe0, 0, 64);
  last_pitch_bend_reset_events_.push_back(events_.size() - 1);
  advance(duration);
}

void MusicEngine::set_velocity(int value) {
  require_range(value, 1, 127, "Velocity");
  velocity_ = value;
}

void MusicEngine::set_channel(int one_based_channel) {
  require_range(one_based_channel, 1, 16, "Channel");
  channel_ = one_based_channel - 1;
}

void MusicEngine::set_gate(double proportion) {
  if (!std::isfinite(proportion) || proportion <= 0.0 || proportion > 1.0) {
    throw std::invalid_argument("Gate must be greater than 0 and at most 1.");
  }
  gate_ = proportion;
}

void MusicEngine::set_tempo(double beats_per_minute) {
  if (!std::isfinite(beats_per_minute) || beats_per_minute < 1.0 ||
      beats_per_minute > 1000.0) {
    throw std::invalid_argument("Tempo must be between 1 and 1000 BPM.");
  }
  tempo_bpm_ = beats_per_minute;
  if (!tempo_changes_.empty() &&
      tempo_changes_.back().beat == beat_position_) {
    tempo_changes_.back().beats_per_minute = tempo_bpm_;
  } else {
    tempo_changes_.push_back({beat_position_, tempo_bpm_});
  }
}

void MusicEngine::set_ratchet(double subdivision_density, RatchetMode mode) {
  if (!std::isfinite(subdivision_density) || subdivision_density < 1.0 ||
      subdivision_density > 64.0) {
    throw std::invalid_argument(
        "Ratchet density must be between 1 and 64, inclusive.");
  }
  pending_ratchet_density_ = subdivision_density;
  pending_ratchet_mode_ = mode;
  ratchet_pending_ = true;
}

void MusicEngine::set_swing(double first_eighth_percent) {
  if (!std::isfinite(first_eighth_percent) || first_eighth_percent < 50.0 ||
      first_eighth_percent > 75.0) {
    throw std::invalid_argument(
        "Swing must be between 50 and 75 percent, inclusive.");
  }

  const SwingChange change{beat_position_, first_eighth_percent / 100.0};
  if (!swing_changes_.empty() &&
      swing_changes_.back().beat == beat_position_) {
    swing_changes_.back() = change;
  } else {
    swing_changes_.push_back(change);
  }
}

void MusicEngine::write_midi_file(const std::filesystem::path& path) const {
  struct EncodedEvent {
    std::uint32_t tick;
    std::uint8_t priority;
    std::vector<std::uint8_t> bytes;
  };

  std::vector<EncodedEvent> encoded;
  encoded.reserve(events_.size() + tempo_changes_.size() + 1);

  for (const auto& tempo_change : tempo_changes_) {
    const auto micros_per_quarter = static_cast<std::uint32_t>(
        std::llround(60000000.0 / tempo_change.beats_per_minute));
    encoded.push_back(
        {beat_to_tick(tempo_change.beat), 0,
         {0xff, 0x51, 0x03,
          static_cast<std::uint8_t>((micros_per_quarter >> 16) & 0xff),
          static_cast<std::uint8_t>((micros_per_quarter >> 8) & 0xff),
          static_cast<std::uint8_t>(micros_per_quarter & 0xff)}});
  }

  for (const auto& event : events_) {
    const auto is_note_off =
        (event.status & 0xf0) == 0x80 ||
        ((event.status & 0xf0) == 0x90 && event.data2 == 0);
    std::vector<std::uint8_t> message{event.status, event.data1};
    if ((event.status & 0xf0) != 0xc0) {
      message.push_back(event.data2);
    }
    const double event_beat =
        swing_applied_ ? event.beat : swung_beat(event.beat);
    encoded.push_back(
        {beat_to_tick(event_beat),
         static_cast<std::uint8_t>(is_note_off ? 1 : 2), std::move(message)});
  }

  std::stable_sort(encoded.begin(), encoded.end(),
                   [](const EncodedEvent& left, const EncodedEvent& right) {
                     if (left.tick != right.tick) {
                       return left.tick < right.tick;
                     }
                     return left.priority < right.priority;
                   });

  std::vector<std::uint8_t> track;
  std::uint32_t previous_tick = 0;
  for (const auto& event : encoded) {
    append_variable_length(track, event.tick - previous_tick);
    track.insert(track.end(), event.bytes.begin(), event.bytes.end());
    previous_tick = event.tick;
  }
  append_variable_length(track, 0);
  track.insert(track.end(), {0xff, 0x2f, 0x00});

  std::ofstream output(path, std::ios::binary);
  if (!output) {
    throw std::runtime_error("Could not open MIDI output file: " + path.string());
  }
  write_fourcc(output, "MThd");
  write_u32(output, 6);
  write_u16(output, 0);  // Single-track Standard MIDI File.
  write_u16(output, 1);
  write_u16(output, kTicksPerBeat);
  write_fourcc(output, "MTrk");
  if (track.size() > std::numeric_limits<std::uint32_t>::max()) {
    throw std::overflow_error("MIDI track is too large.");
  }
  write_u32(output, static_cast<std::uint32_t>(track.size()));
  output.write(reinterpret_cast<const char*>(track.data()),
               static_cast<std::streamsize>(track.size()));
  if (!output) {
    throw std::runtime_error("Failed while writing MIDI output file: " +
                             path.string());
  }
}

}  // namespace logo_midi
