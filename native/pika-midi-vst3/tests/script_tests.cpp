#include "pika_music_runtime.hpp"
#include "pika_audio_runtime.hpp"
#include "pika_clock_scheduler.hpp"
#include "pika_editor_assistance.hpp"

#include <algorithm>
#include <array>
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

void test_prepared_audio_math() {
  const std::array<float, 4> input = {-1.0f, -0.5f, 0.0f, 0.5f};
  std::array<float, 4> output{};
  PikaMidi::PreparedAudioScript gain_and_offset(
      "import audio\n"
      "audio.gain(0.5)\n"
      "audio.offset(0.25)\n");
  require(gain_and_offset.is_valid(), gain_and_offset.error().c_str());
  const auto first = gain_and_offset.process(input.data(), output.data(),
                                             input.size(), 48000.0);
  require(first.succeeded(), first.message);
  const std::array<float, 4> expected = {-0.25f, 0.0f, 0.25f, 0.5f};
  for (std::size_t index = 0; index < expected.size(); ++index) {
    require(std::abs(output[index] - expected[index]) < 1e-6f,
            "block gain and offset should match scalar math");
  }
  const auto second = gain_and_offset.process(input.data(), output.data(),
                                              input.size(), 48000.0);
  require(second.succeeded(), second.message);
  for (std::size_t index = 0; index < expected.size(); ++index) {
    require(std::abs(output[index] - expected[index]) < 1e-6f,
            "prepared block scripts should be reusable");
  }
  auto in_place = input;
  const auto in_place_result = gain_and_offset.process(
      in_place.data(), in_place.data(), in_place.size(), 48000.0);
  require(in_place_result.succeeded(), in_place_result.message);
  require(std::equal(in_place.begin(), in_place.end(), expected.begin(),
                     [](float actual, float target) {
                       return std::abs(actual - target) < 1e-6f;
                     }),
          "block math should support aliased input and output buffers");

  PikaMidi::PreparedAudioScript sine(
      "import audio\n"
      "audio.sine_mix(1.0, 0.5)\n");
  require(sine.is_valid(), sine.error().c_str());
  std::array<float, 4> silence{};
  const auto sine_first = sine.process(silence.data(), output.data(),
                                       silence.size(), 8.0);
  require(sine_first.succeeded(), sine_first.message);
  const double phase_step = 3.14159265358979323846 / 4.0;
  for (std::size_t index = 0; index < output.size(); ++index) {
    const auto expected_sample =
        static_cast<float>(0.5 * std::sin(phase_step * index));
    require(std::abs(output[index] - expected_sample) < 1e-6f,
            "native sine mixing should match scalar sine values");
  }
  const auto sine_second = sine.process(silence.data(), output.data(),
                                        silence.size(), 8.0);
  require(sine_second.succeeded(), sine_second.message);
  for (std::size_t index = 0; index < output.size(); ++index) {
    const auto expected_sample = static_cast<float>(
        0.5 * std::sin(phase_step * (index + output.size())));
    require(std::abs(output[index] - expected_sample) < 1e-6f,
            "native sine phase should continue across audio blocks");
  }

  PikaMidi::PreparedAudioScript invalid_sine(
      "import audio\n"
      "audio.sine_mix(5.0, 0.5)\n");
  require(invalid_sine.is_valid(), invalid_sine.error().c_str());
  output.fill(1.0f);
  const auto invalid_frequency = invalid_sine.process(
      silence.data(), output.data(), silence.size(), 8.0);
  require(invalid_frequency.status ==
              PikaMidi::AudioProcessStatus::kAudioCommandError,
          "sine frequency above Nyquist should be rejected");
  require(std::all_of(output.begin(), output.end(),
                      [](float sample) { return sample == 0.0f; }),
          "a failed block should restore its original input samples");
  std::array<float, 4> aliased_failure = {0.1f, 0.2f, 0.3f, 0.4f};
  const auto original_aliased_failure = aliased_failure;
  const auto aliased_result = invalid_sine.process(
      aliased_failure.data(), aliased_failure.data(), aliased_failure.size(),
      8.0);
  require(!aliased_result.succeeded() &&
              aliased_failure == original_aliased_failure,
          "a failed in-place block should restore the input samples");

  std::array<float, PikaMidi::kMaximumAudioBlockFrames + 1> oversized{};
  const auto too_large = gain_and_offset.process(
      oversized.data(), oversized.data(), oversized.size(), 48000.0);
  require(too_large.status == PikaMidi::AudioProcessStatus::kBlockTooLarge,
          "audio blocks above the fixed bound should be rejected");
  const auto missing_buffer =
      gain_and_offset.process(nullptr, nullptr, 4, 48000.0);
  require(missing_buffer.status ==
              PikaMidi::AudioProcessStatus::kInvalidBuffer,
          "non-empty audio blocks must provide valid buffers");
  std::array<float, PikaMidi::kMaximumAudioBlockFrames> maximum_block{};
  const auto maximum_result = gain_and_offset.process(
      maximum_block.data(), maximum_block.data(), maximum_block.size(),
      48000.0);
  require(maximum_result.succeeded(),
          "the largest allowed audio block should run");

  output.fill(1.0f);
  const auto invalid_rate =
      gain_and_offset.process(input.data(), output.data(), input.size(), 0.0);
  require(invalid_rate.status ==
              PikaMidi::AudioProcessStatus::kInvalidSampleRate &&
              std::all_of(output.begin(), output.end(),
                          [](float sample) { return sample == 1.0f; }),
          "invalid sample rates should fail before changing the output");

  PikaMidi::PreparedAudioScript endless_audio_script(
      "while True:\n"
      "    pass\n");
  require(endless_audio_script.is_valid(),
          endless_audio_script.error().c_str());
  const auto bounded_result = endless_audio_script.process(
      input.data(), output.data(), input.size(), 48000.0);
  require(bounded_result.status ==
              PikaMidi::AudioProcessStatus::kInstructionLimit,
          "effect scripts must obey a per-block instruction bound");
}

}  // namespace

int main() {
  test_editor_assistance();
  test_prepared_audio_math();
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

  PikaMidi::PreparedMusicScript prepared(
      "import music\n"
      "music.note(60, 0.5)\n"
      "music.rest(0.25)\n"
      "music.note(64, 0.5)\n");
  require(prepared.is_valid(), prepared.error().c_str());
  const auto prepared_first_run = prepared.run();
  const auto prepared_second_run = prepared.run();
  require(prepared_first_run.succeeded, prepared_first_run.error.c_str());
  require(prepared_second_run.succeeded, prepared_second_run.error.c_str());
  require(prepared_first_run.plan.events.size() ==
              prepared_second_run.plan.events.size() &&
              std::equal(prepared_first_run.plan.events.begin(),
                         prepared_first_run.plan.events.end(),
                         prepared_second_run.plan.events.begin(),
                         [](const auto& first, const auto& second) {
                           return std::abs(first.beat - second.beat) < 1e-9 &&
                                  first.status == second.status &&
                                  first.data1 == second.data1 &&
                                  first.data2 == second.data2;
                         }),
          "prepared Python scripts should execute repeatedly without stale state");

  const auto python_function = PikaMidi::compileMusicScript(
      "import music\n"
      "def add_interval(root, interval):\n"
      "    return root + interval\n"
      "music.note(add_interval(48, 12), 0.5)\n");
  require(python_function.succeeded, python_function.error.c_str());
  require(python_function.plan.events.front().data1 == 60,
          "the compact profile should retain user-defined Python functions");

  const auto python_random = PikaMidi::compileMusicScript(
      "import music\n"
      "import random\n"
      "pitch = 60 + int(random.random() * 12)\n"
      "music.note(pitch, 0.5)\n");
  require(python_random.succeeded, python_random.error.c_str());

  const auto file_access = PikaMidi::compileMusicScript(
      "import os\n"
      "os.listdir('.')\n");
  require(!file_access.succeeded,
          "music scripts must not be able to import filesystem APIs");

  const auto network_access =
      PikaMidi::compileMusicScript("import socket\n");
  require(!network_access.succeeded,
          "music scripts must not be able to import network APIs");

  const auto builtin_file_access =
      PikaMidi::compileMusicScript("open('script.txt', 'w')\n");
  require(!builtin_file_access.succeeded,
          "music scripts must not have a built-in file open function");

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
