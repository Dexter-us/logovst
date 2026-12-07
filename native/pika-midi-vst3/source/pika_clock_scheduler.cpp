#include "pika_clock_scheduler.hpp"

#include <algorithm>
#include <cmath>

namespace PikaMidi {
namespace {

constexpr std::size_t kMaximumTransitionsPerBlock = 32768;

}  // namespace

void ClockTimeScheduler::reset() {
  initialized_ = false;
  waiting_ = false;
  segment_index_ = 0;
  segment_start_beat_ = 0.0;
  wait_elapsed_seconds_ = 0.0;
  expected_next_beat_ = 0.0;
}

void ClockTimeScheduler::advance_segment(const MidiPlan& plan,
                                         double playhead_beat,
                                         double beats_per_sample,
                                         std::int32_t sample_offset) {
  ++segment_index_;
  if (segment_index_ >= plan.clock_segments.size()) {
    segment_index_ = 0;
  }
  segment_start_beat_ =
      playhead_beat + static_cast<double>(sample_offset) * beats_per_sample;
  waiting_ = false;
  wait_elapsed_seconds_ = 0.0;
}

bool ClockTimeScheduler::push_event(
    const logo_midi::MidiEvent& event, std::int32_t sample_offset,
    std::size_t& order, std::vector<ClockScheduledEvent>& output) {
  if (sample_offset < 0 || sample_offset > 0x7fffffff ||
      output.size() == output.capacity()) {
    return false;
  }
  output.push_back({sample_offset, &event, order++});
  return true;
}

bool ClockTimeScheduler::schedule(
    const MidiPlan& plan, double playhead_beat, double tempo,
    double sample_rate, std::int32_t sample_count,
    std::vector<ClockScheduledEvent>& output) {
  output.clear();
  if (plan.clock_segments.empty() || sample_count <= 0 ||
      !std::isfinite(playhead_beat) || !std::isfinite(tempo) || tempo <= 0.0 ||
      !std::isfinite(sample_rate) || sample_rate <= 0.0) {
    reset();
    return false;
  }

  const double beats_per_sample = tempo / (60.0 * sample_rate);
  if (!std::isfinite(beats_per_sample) || beats_per_sample <= 0.0) {
    reset();
    return false;
  }
  const double tolerance = std::max(1e-6, beats_per_sample * 4.0);
  if (!initialized_ ||
      std::abs(playhead_beat - expected_next_beat_) > tolerance ||
      segment_index_ >= plan.clock_segments.size()) {
    reset();
    initialized_ = true;
    segment_start_beat_ = playhead_beat;
  }

  std::int32_t cursor = 0;
  std::size_t event_order = 0;
  std::size_t transitions = 0;
  while (cursor < sample_count ||
         (cursor == sample_count && waiting_ &&
          plan.clock_segments[segment_index_].wait_seconds <=
              wait_elapsed_seconds_)) {
    if (++transitions > kMaximumTransitionsPerBlock) {
      reset();
      return false;
    }
    const auto& segment = plan.clock_segments[segment_index_];
    if (!waiting_) {
      const double segment_end_beat =
          segment_start_beat_ + segment.beat_length;
      const double current_beat =
          playhead_beat + static_cast<double>(cursor) * beats_per_sample;
      if (segment.beat_length <= 0.0 ||
          current_beat >= segment_end_beat - 1e-12) {
        waiting_ = true;
        wait_elapsed_seconds_ = 0.0;
        continue;
      }

      const double end_sample_float =
          (segment_end_beat - playhead_beat) / beats_per_sample;
      const auto boundary_sample = static_cast<std::int32_t>(
          std::clamp(std::ceil(end_sample_float - 1e-9),
                     static_cast<double>(cursor),
                     static_cast<double>(sample_count)));
      for (const auto& event : segment.beat_events) {
        const double event_beat = segment_start_beat_ + event.position;
        if (event_beat >= segment_end_beat - 1e-12) {
          continue;
        }
        const double event_sample_float =
            (event_beat - playhead_beat) / beats_per_sample;
        const auto event_sample = static_cast<std::int32_t>(
            std::floor(event_sample_float + 1e-9));
        if (event_sample < cursor || event_sample >= boundary_sample ||
            event_sample >= sample_count) {
          continue;
        }
        if (!push_event(event.event, event_sample, event_order, output)) {
          reset();
          return false;
        }
      }

      if (boundary_sample >= sample_count) {
        cursor = sample_count;
        break;
      }
      cursor = boundary_sample;
      waiting_ = true;
      wait_elapsed_seconds_ = 0.0;
      continue;
    }

    const double remaining_wait =
        std::max(0.0, segment.wait_seconds - wait_elapsed_seconds_);
    if (remaining_wait <= 1e-12) {
      advance_segment(plan, playhead_beat, beats_per_sample, cursor);
      continue;
    }
    const auto available_samples = sample_count - cursor;
    const double available_seconds =
        static_cast<double>(available_samples) / sample_rate;
    const bool wait_completes = remaining_wait <= available_seconds + 1e-12;
    const double elapsed_this_block =
        wait_completes ? remaining_wait : available_seconds;
    const double wait_window_end =
        wait_elapsed_seconds_ + elapsed_this_block;
    const auto wait_end_sample = static_cast<std::int32_t>(
        std::clamp(
            static_cast<double>(cursor) +
                std::ceil(remaining_wait * sample_rate - 1e-9),
            static_cast<double>(cursor),
            static_cast<double>(sample_count)));
    for (const auto& event : segment.wait_events) {
      if (event.position + 1e-12 < wait_elapsed_seconds_ ||
          event.position >= wait_window_end - 1e-12) {
        continue;
      }
      const auto event_sample = static_cast<std::int32_t>(
          static_cast<double>(cursor) +
          std::floor((event.position - wait_elapsed_seconds_) * sample_rate +
                     1e-9));
      if (event_sample < cursor || event_sample >= wait_end_sample ||
          event_sample >= sample_count) {
        continue;
      }
      if (!push_event(event.event, event_sample, event_order, output)) {
        reset();
        return false;
      }
    }

    if (!wait_completes) {
      wait_elapsed_seconds_ += elapsed_this_block;
      cursor = sample_count;
      break;
    }
    cursor = wait_end_sample;
    advance_segment(plan, playhead_beat, beats_per_sample, cursor);
  }

  expected_next_beat_ =
      playhead_beat + static_cast<double>(sample_count) * beats_per_sample;
  return true;
}

}  // namespace PikaMidi
