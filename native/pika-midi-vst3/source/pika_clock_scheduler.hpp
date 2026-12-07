#pragma once

#include "pika_music_runtime.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace PikaMidi {

struct ClockScheduledEvent {
  std::int32_t sample_offset = 0;
  const logo_midi::MidiEvent* event = nullptr;
  std::size_t order = 0;
};

class ClockTimeScheduler {
 public:
  void reset();
  bool schedule(const MidiPlan& plan, double playhead_beat, double tempo,
                double sample_rate, std::int32_t sample_count,
                std::vector<ClockScheduledEvent>& output);

 private:
  void advance_segment(const MidiPlan& plan, double playhead_beat,
                       double beats_per_sample, std::int32_t sample_offset);
  bool push_event(const logo_midi::MidiEvent& event, std::int32_t sample_offset,
                  std::size_t& order,
                  std::vector<ClockScheduledEvent>& output);

  bool initialized_ = false;
  bool waiting_ = false;
  std::size_t segment_index_ = 0;
  double segment_start_beat_ = 0.0;
  double wait_elapsed_seconds_ = 0.0;
  double expected_next_beat_ = 0.0;
};

}  // namespace PikaMidi
