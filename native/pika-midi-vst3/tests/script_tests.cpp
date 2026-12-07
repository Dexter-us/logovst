#include "pika_music_runtime.hpp"
#include "pika_clock_scheduler.hpp"
#include "pika_editor_assistance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace {

void require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(1);
  }
}

void require_example(const char* path, const char* description) {
  std::ifstream example_file(path, std::ios::binary);
  require(static_cast<bool>(example_file), description);
  const std::string example{
      std::istreambuf_iterator<char>(example_file),
      std::istreambuf_iterator<char>()};
  const auto result = PikaMidi::compileMusicScript(example);
  if (!result.succeeded) {
    std::cerr << "FAIL: " << description << ": " << result.error << '\n';
    std::exit(1);
  }
  require(!result.plan.events.empty(), description);
}

void test_editor_assistance() {
  const std::u32string script =
      U"for pitch in range(3):\n"
      U"    music.note(36, 0.5)  # kick\n";
  const auto spans = PikaMidi::highlight_python_script(script);
  const auto has_kind_at = [&](std::size_t position,
                               PikaMidi::PikaSyntaxKind kind) {
    return std::any_of(spans.begin(), spans.end(),
                       [&](const PikaMidi::PikaSyntaxSpan& span) {
                         return span.kind == kind && span.start <= position &&
                                position < span.start + span.length;
                       });
  };
  require(has_kind_at(script.find(U"for"), PikaMidi::PikaSyntaxKind::Keyword),
          "Python keywords should be highlighted");
  require(has_kind_at(script.find(U"music.note") + 6,
                      PikaMidi::PikaSyntaxKind::MusicFunction),
          "music module calls should be highlighted");
  require(has_kind_at(script.find(U"0.5"),
                      PikaMidi::PikaSyntaxKind::Number),
          "Python numbers should be highlighted");
  require(has_kind_at(script.find(U"# kick"),
                      PikaMidi::PikaSyntaxKind::Comment),
          "Python comments should be highlighted");
  for (std::size_t index = 1; index < spans.size(); ++index) {
    const auto& previous = spans[index - 1];
    require(previous.start + previous.length <= spans[index].start,
            "Python syntax spans must not overlap when rendered");
  }

  const auto suggestions = PikaMidi::find_pika_commands("music.ra", 4);
  require(suggestions.size() == 2 &&
              suggestions[0].name == "music.ratchet" &&
              suggestions[1].name == "music.ratchet_spacing",
          "music command completion should filter by typed prefix");
  const std::u32string call = U"music.note(60, 0.5)";
  const auto hint =
      PikaMidi::pika_command_hint_at(call, call.find(U"0.5") + 1);
  require(hint.has_value() && hint->signature == "music.note(pitch, beats)" &&
              hint->parameter.find("beats") != std::string::npos,
          "Python calls should show the active parameter hint");
}

}  // namespace

int main() {
  test_editor_assistance();
#if defined(PIKA_MIDI_EXAMPLE_PATH)
  require_example(PIKA_MIDI_EXAMPLE_PATH,
                  "the bundled bass-loop example should compile");
#endif
#if defined(PIKA_MIDI_MATH_EXAMPLE_PATH)
  require_example(PIKA_MIDI_MATH_EXAMPLE_PATH,
                  "the Python math example should compile");
#endif
#if defined(PIKA_MIDI_COMMANDS_EXAMPLE_PATH)
  require_example(PIKA_MIDI_COMMANDS_EXAMPLE_PATH,
                  "the music-command example should compile");
#endif

  const auto python_math = PikaMidi::compileMusicScript(
      "import math\n"
      "import music\n"
      "octave = int(math.sqrt(12 ** 2))\n"
      "music.note(48 + octave, 0.5)\n");
  require(python_math.succeeded, python_math.error.c_str());
  require(python_math.plan.events.front().data1 == 60,
          "math.sqrt should be available to scripts and return numeric values");

  const auto sequence = PikaMidi::compileMusicScript(
      "import music\n"
      "music.tempo(110)\n"
      "music.channel(1)\n"
      "music.velocity(96)\n"
      "music.gate(0.8)\n"
      "for pitch in [60, 64, 67]:\n"
      "    music.note(pitch, 0.5)\n"
      "    music.rest(0.25)\n");
  require(sequence.succeeded, sequence.error.c_str());
  require(sequence.plan.events.size() == 6,
          "three notes should produce three note-on/off pairs");
  require(sequence.plan.cycle_beats == 2.25,
          "for-loop note and rest durations should advance the timeline");
  require(sequence.plan.tempo_changes.front().beats_per_minute == 110.0,
          "tempo command should update the embedded plan");

  const auto chord = PikaMidi::compileMusicScript(
      "import music\n"
      "music.chord([60, 64, 67], 1.0)\n");
  require(chord.succeeded, chord.error.c_str());
  require(chord.plan.events.size() == 6,
          "list-valued chord arguments should emit three note pairs");

  const auto timed = PikaMidi::compileMusicScript(
      "import music\n"
      "music.tempo(120)\n"
      "music.note(60, 1)\n"
      "music.wait(60)\n"
      "music.note(62, 1)\n");
  require(timed.succeeded, timed.error.c_str());
  require(timed.plan.clock_segments.size() == 2,
          "WAIT should split the fixed-clock timeline into two beat segments");
  require(std::abs(timed.plan.clock_segments[0].beat_length - 1.0) < 1e-9,
          "the first segment should retain its musical beat duration");
  require(std::abs(timed.plan.clock_segments[0].wait_seconds - 1.0) < 1e-9,
          "Logo WAIT ticks should preserve their exact clock duration");
  require(std::abs(timed.plan.clock_segments[1].beat_length - 1.0) < 1e-9,
          "the second segment should retain its musical beat duration");

  const auto bytes = PikaMidi::encodeMidiPlan(sequence.plan);
  PikaMidi::MidiPlan decoded;
  std::string error;
  require(PikaMidi::decodeMidiPlan(bytes.data(), bytes.size(), decoded, error),
          error.c_str());
  require(decoded.events.size() == sequence.plan.events.size(),
          "MIDI plan should survive message serialization");
  require(decoded.cycle_beats == sequence.plan.cycle_beats,
          "serialized plan should preserve its loop length");
  const auto timed_bytes = PikaMidi::encodeMidiPlan(timed.plan);
  PikaMidi::MidiPlan decoded_timed;
  require(PikaMidi::decodeMidiPlan(timed_bytes.data(), timed_bytes.size(),
                                   decoded_timed, error),
          error.c_str());
  require(decoded_timed.clock_segments.size() == 2 &&
              std::abs(decoded_timed.clock_segments[0].wait_seconds - 1.0) <
                  1e-9,
          "MIDI messages should preserve clock-time WAIT segments");

  PikaMidi::MidiPlan fixed_wait_plan;
  fixed_wait_plan.clock_segments = {
      {1.0,
       1.0,
       {{0.0, {0.0, 0x90, 60, 96}}, {0.5, {0.5, 0x80, 60, 0}}},
       {}},
      {1.0, 0.0, {{0.0, {0.0, 0x90, 62, 96}}}, {}}};
  PikaMidi::ClockTimeScheduler scheduler;
  std::vector<PikaMidi::ClockScheduledEvent> scheduled;
  scheduled.reserve(32);
  require(scheduler.schedule(fixed_wait_plan, 0.0, 60.0, 100.0, 300,
                             scheduled),
          "clock-time scheduler should accept a valid host block");
  require(scheduled.size() == 3 && scheduled[0].sample_offset == 0 &&
              scheduled[1].sample_offset == 50 &&
              scheduled[2].sample_offset == 200,
          "a one-second WAIT should remain one second at 60 DAW BPM");

  scheduler.reset();
  require(scheduler.schedule(fixed_wait_plan, 0.0, 120.0, 100.0, 200,
                             scheduled),
          "clock-time scheduler should accept a faster host tempo");
  require(scheduled.size() == 3 && scheduled[1].sample_offset == 25 &&
              scheduled[2].sample_offset == 150,
          "a one-second WAIT should stay fixed when DAW tempo changes");

  scheduler.reset();
  require(scheduler.schedule(fixed_wait_plan, 0.0, 120.0, 100.0, 100,
                             scheduled),
          "clock-time scheduler should start a wait across blocks");
  require(scheduler.schedule(fixed_wait_plan, 2.0, 60.0, 100.0, 100,
                             scheduled),
          "clock-time scheduler should survive host tempo automation");
  require(!scheduled.empty() && scheduled.back().sample_offset == 50,
          "WAIT elapsed seconds should continue across a DAW tempo change");

  const auto expressive = PikaMidi::compileMusicScript(
      "import music\n"
      "music.pitch_bend(8192)\n"
      "music.slide(60, 72, 1)\n"
      "music.ratchet(4.1)\n"
      "music.note(60, 0.5)\n"
      "music.ratchet_spacing(4.1)\n"
      "music.note(62, 0.5)\n");
  require(expressive.succeeded, expressive.error.c_str());
  require(std::any_of(expressive.plan.events.begin(),
                      expressive.plan.events.end(),
                      [](const logo_midi::MidiEvent& event) {
                        return (event.status & 0xf0) == 0xe0;
                      }),
          "pitch-bend and slide commands should create MIDI pitch events");

  const auto invalid_note =
      PikaMidi::compileMusicScript("import music\nmusic.note(200, 1)\n");
  require(!invalid_note.succeeded, "out-of-range pitches should be rejected");
  require(invalid_note.error.find("Pitch") != std::string::npos,
          "music command errors should be shown to the editor");

  const auto endless_loop = PikaMidi::compileMusicScript(
      "while True:\n"
      "    pass\n");
  require(!endless_loop.succeeded,
          "unbounded Python loops must be stopped by the instruction budget");
  require(endless_loop.error.find("safety limit") != std::string::npos,
          "instruction limit failures should be explained clearly");

  const auto caught_endless_loop = PikaMidi::compileMusicScript(
      "try:\n"
      "    while True:\n"
      "        pass\n"
      "except RuntimeError:\n"
      "    pass\n");
  require(!caught_endless_loop.succeeded,
          "Python exception handlers must not catch the safety stop");

  const auto dynamic_exec =
      PikaMidi::compileMusicScript("exec('while True: pass')\n");
  require(!dynamic_exec.succeeded,
          "dynamic exec must be disabled to preserve the execution limit");

  const auto too_short_loop = PikaMidi::compileMusicScript(
      "import music\n"
      "music.note(60, 0.001)\n");
  require(!too_short_loop.succeeded,
          "very short MIDI loops should be rejected before playback");

  auto corrupt_bytes = bytes;
  corrupt_bytes[0] ^= 0xff;
  require(!PikaMidi::decodeMidiPlan(corrupt_bytes.data(),
                                    corrupt_bytes.size(), decoded, error),
          "invalid MIDI plan messages should be rejected");

  std::cout << "PikaPython music scripts compile, schedule and stay bounded.\n";
  return 0;
}
