#include "pitch_delay_dsp.hpp"
#include "pitch_delay_plan.hpp"

#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace {

void require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

PyShiftDelay::DelayPlan impulsePlan(double milliseconds,
                                    double semitones = 0.0) {
  PyShiftDelay::DelayPlan plan;
  plan.tap_count = 1;
  plan.taps[0] = {milliseconds, PyShiftDelay::TimeUnit::Milliseconds,
                  semitones, 0.0, 1.0};
  return plan;
}

void testPythonDelayCommandsCompile() {
  const auto result = PyShiftDelay::compileScript(
      "import delay\n"
      "delay.tap_ms(250, 7, 0.3, 0.8)\n"
      "delay.tap_beats(0.5, -12, 0.2, 0.6)\n");
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 2, "both delay taps should compile");
  require(result.plan.taps[0].time_unit ==
              PyShiftDelay::TimeUnit::Milliseconds,
          "tap_ms should retain millisecond timing");
  require(result.plan.taps[1].time_unit == PyShiftDelay::TimeUnit::Beats,
          "tap_beats should retain beat timing");
  require(std::abs(result.plan.taps[0].semitones - 7.0) < 1e-9,
          "tap pitch should be preserved");
}

void testPythonLimitsAndErrors() {
  const auto too_fast =
      PyShiftDelay::compileScript("import delay\ndelay.tap_ms(5, 0, 0, 1)\n");
  require(!too_fast.succeeded(), "sub-10 ms taps should be rejected");

  const auto invalid_pitch = PyShiftDelay::compileScript(
      "import delay\ndelay.tap_beats(0.5, 13, 0, 1)\n");
  require(!invalid_pitch.succeeded(), "pitch outside one octave is rejected");

  const auto too_many = PyShiftDelay::compileScript(
      "import delay\n"
      "for n in range(17):\n"
      "    delay.tap_ms(100, 0, 0, 1)\n");
  require(!too_many.succeeded(), "scripts cannot define more than 16 taps");

  const auto no_taps =
      PyShiftDelay::compileScript("import delay\nvalue = 3 * 7\n");
  require(!no_taps.succeeded(), "a runnable script must define a tap");

  const auto filesystem_access =
      PyShiftDelay::compileScript("open('notes.txt', 'w')\n");
  require(!filesystem_access.succeeded(),
          "the effect runtime must not expose file access");
  const auto unregistered_module = PyShiftDelay::compileScript(
      "import os\nimport delay\ndelay.tap_ms(100, 0, 0, 1)\n");
  require(!unregistered_module.succeeded(),
          "the effect runtime must reject unregistered modules");
  const auto unbounded = PyShiftDelay::compileScript(
      "import delay\nwhile True:\n    pass\n");
  require(!unbounded.succeeded(),
          "Python loops must stop at the prepared-script instruction limit");
}

void testPythonMathAndLoopsCompile() {
  const auto result = PyShiftDelay::compileScript(
      "import math\n"
      "import delay\n"
      "for step in range(4):\n"
      "    pitch = math.sin(step * math.pi / 2) * 12\n"
      "    delay.tap_beats(0.5 * (step + 1), pitch, 0.2, 0.65)\n");
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 4,
          "Python loops and math should produce four delay taps");
}

void testPythonRandomModuleCompilesAndSeedsRepeatably() {
  constexpr std::string_view source =
      "import random\n"
      "import delay\n"
      "random.seed(7)\n"
      "for step in range(4):\n"
      "    pitch = random.uniform(-0.5, 0.5)\n"
      "    interval = 0.5 + random.random() * 0.25\n"
      "    delay.tap_beats(interval, pitch, 0.2, 0.6)\n";
  const auto first = PyShiftDelay::compileScript(source);
  const auto second = PyShiftDelay::compileScript(source);
  require(first.succeeded(), first.error);
  require(second.succeeded(), second.error);
  require(first.plan.tap_count == 4 && second.plan.tap_count == 4,
          "seeded random loops should generate four delay taps");
  for (std::size_t index = 0; index < first.plan.tap_count; ++index) {
    require(first.plan.taps[index].time == second.plan.taps[index].time &&
                first.plan.taps[index].semitones ==
                    second.plan.taps[index].semitones,
            "the same random seed should create the same prepared tap plan");
  }
}

void testSwingAndRatchetCommands() {
  const auto result = PyShiftDelay::compileScript(
      "import delay\n"
      "delay.swing(58)\n"
      "delay.ratchet(4.1)\n"
      "delay.tap_beats(1.0, 7, 0.18, 0.6)\n"
      "delay.ratchet_spacing(4.1)\n"
      "delay.tap_beats(1.0, -5, 0.12, 0.45)\n"
      "delay.tap_beats(1.5, 12, 0.08, 0.35)\n");
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 8,
          "4.1 ratchet, spacing-only, and ordinary tap should create 8 echoes");
  require(std::abs(result.plan.taps[0].time - (1.0 / 4.1) * 1.16) < 1e-9,
          "swing should use the same eighth-note map as PyLogo Groove");
  require(std::abs(result.plan.taps[4].time - result.plan.taps[0].time) <
              1e-9,
          "spacing-only ratchet should preserve fractional subdivision timing");
  require(std::abs(result.plan.taps[7].time - 1.58) < 1e-9,
          "ordinary beat taps should also receive swing timing");

  const auto ratchet_milliseconds = PyShiftDelay::compileScript(
      "import delay\n"
      "delay.ratchet(4)\n"
      "delay.tap_ms(250, 0, 0.2, 0.5)\n");
  require(!ratchet_milliseconds.succeeded(),
          "ratchet must apply only to beat-based taps");

  const auto too_short = PyShiftDelay::compileScript(
      "import delay\n"
      "delay.ratchet(16)\n"
      "delay.tap_beats(1.0 / 64, 0, 0.2, 0.5)\n");
  require(!too_short.succeeded(),
          "ratchet subdivisions shorter than 1/64 beat should be rejected");
}

void testSwingRatchetExampleCompiles() {
  std::ifstream input(PYSHIFT_DELAY_EXAMPLE_PATH);
  require(input.good(), "the swing/ratchet example should be present");
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  const auto result = PyShiftDelay::compileScript(source);
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 8,
          "the swing/ratchet example should compile to eight echo taps");
}

void testMusicCommandsCreateBeatTaps() {
  const auto result = PyShiftDelay::compileScript(
      "import music\n"
      "music.velocity(100)\n"
      "music.gate(0.5)\n"
      "music.note(60, 0.5)\n"
      "music.rest(0.25)\n"
      "music.velocity(64)\n"
      "music.note(72, 0.5)\n"
      "music.chord([60, 64, 67], 0.5)\n");
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 5,
          "notes and chord pitches should generate five taps");
  require(std::abs(result.plan.taps[0].time - 0.25) < 1e-9,
          "the first tap should occur at the note end");
  require(std::abs(result.plan.taps[1].time - 1.0) < 1e-9,
          "a rest should move later tap times forward");
  require(result.plan.taps[2].time == result.plan.taps[3].time &&
              result.plan.taps[3].time == result.plan.taps[4].time,
          "chord notes should create simultaneous taps");
  require(result.plan.taps[0].semitones == 0.0 &&
              result.plan.taps[1].semitones == 12.0 &&
              result.plan.taps[4].semitones == 7.0,
          "MIDI pitches should map to shifts relative to note 60");
  require(std::abs(result.plan.taps[0].level - 100.0 / 127.0) < 1e-9 &&
              std::abs(result.plan.taps[1].level - 64.0 / 127.0) < 1e-9,
          "MIDI velocity should set tap level");
  require(std::abs(result.plan.taps[0].feedback - 0.25) < 1e-9,
          "music-generated taps should use the documented feedback default");
}

void testMusicSwingRatchetAndWaitCreateTaps() {
  const auto ratchets = PyShiftDelay::compileScript(
      "import music\n"
      "music.swing(58)\n"
      "music.ratchet(4.1)\n"
      "music.note(60, 1.0)\n");
  require(ratchets.succeeded(), ratchets.error);
  require(ratchets.plan.tap_count == 5,
          "each generated ratchet note should become a tap");
  require(std::abs(ratchets.plan.taps.front().time -
                   (0.8 / 4.1) * 1.16) < 1e-9,
          "swing and ratchet timing should match the music scheduler");

  const auto waited =
      PyShiftDelay::compileScript("import music\nmusic.wait(30)\nmusic.note(60, 1)\n",
                                  120.0);
  require(waited.succeeded(), waited.error);
  require(std::abs(waited.plan.taps[0].time - 1.8) < 1e-9,
          "WAIT should advance beat-following tap positions");
  const auto slower_wait =
      PyShiftDelay::compileScript("import music\nmusic.wait(30)\nmusic.note(60, 1)\n",
                                  60.0);
  require(slower_wait.succeeded(), slower_wait.error);
  require(std::abs(slower_wait.plan.taps[0].time - 1.3) < 1e-9,
          "WAIT beat conversion should use the selected internal tempo");
}

void testMusicTapProfileSupportsSeededRandomAndRejectsOtherModules() {
  constexpr std::string_view randomized_source =
      "import random\n"
      "import music\n"
      "random.seed(42)\n"
      "for step in range(4):\n"
      "    pitch = 60 + random.randint(0, 12)\n"
      "    music.note(pitch, 0.5)\n"
      "    music.rest(0.25)\n";
  const auto randomized = PyShiftDelay::compileScript(randomized_source);
  const auto repeated = PyShiftDelay::compileScript(randomized_source);
  require(randomized.succeeded(), randomized.error);
  require(repeated.succeeded(), repeated.error);
  require(randomized.plan.tap_count == 4,
          "seeded random music should create four taps");
  for (std::size_t index = 0; index < randomized.plan.tap_count; ++index) {
    require(randomized.plan.taps[index].semitones ==
                    repeated.plan.taps[index].semitones &&
                randomized.plan.taps[index].time == repeated.plan.taps[index].time,
            "music random values should repeat when the seed is unchanged");
  }

  const auto operating_system = PyShiftDelay::compileScript(
      "import music\nimport os\nmusic.note(60, 1)\n");
  require(!operating_system.succeeded(),
          "the music tap profile must not expose arbitrary modules");

  const auto midi_output = PyShiftDelay::compileScript(
      "import music\nmusic.pitch_bend(8192)\nmusic.note(60, 1)\n");
  require(!midi_output.succeeded(),
          "the audio effect must reject MIDI-output-only commands");

  const auto file_access = PyShiftDelay::compileScript(
      "import music\nopen('notes.txt', 'w')\nmusic.note(60, 1)\n");
  require(!file_access.succeeded(),
          "the music tap profile must not expose file access");
}

void testMusicTapExampleCompiles() {
  std::ifstream input(PYSHIFT_DELAY_MUSIC_EXAMPLE_PATH);
  require(input.good(), "the note-driven music example should be present");
  const std::string source((std::istreambuf_iterator<char>(input)),
                           std::istreambuf_iterator<char>());
  const auto result = PyShiftDelay::compileScript(source);
  require(result.succeeded(), result.error);
  require(result.plan.tap_count == 9,
          "the note-driven example should compile to nine echo taps");
}

void testIndependentAndTapeTiming() {
  constexpr double sample_rate = 48000.0;
  constexpr std::size_t frame_count = 8000;
  std::array<float, frame_count> input{};
  std::array<float, frame_count> output{};
  input[0] = 1.0F;
  const float* inputs[] = {input.data()};
  float* outputs[] = {output.data()};

  PyShiftDelay::PitchDelayDsp dsp;
  require(dsp.prepare(sample_rate), "DSP should prepare at 48 kHz");

  dsp.setPlan(impulsePlan(100.0, 12.0));
  dsp.process(inputs, outputs, 1, frame_count, 120.0, 120.0, true, 1.0F,
              PyShiftDelay::PitchMode::Independent);
  double independent_early_energy = 0.0;
  double independent_later_energy = 0.0;
  for (std::size_t index = 60 * 48; index < 90 * 48; ++index) {
    independent_early_energy += std::abs(output[index]);
  }
  for (std::size_t index = 110 * 48; index < 150 * 48; ++index) {
    independent_later_energy += std::abs(output[index]);
  }
  require(independent_early_energy < 1e-5,
          "independent pitch does not pull the echo earlier");
  require(independent_later_energy > 0.1,
          "independent pitch still produces the shifted echo");

  output.fill(0.0F);
  dsp.reset();
  dsp.setPlan(impulsePlan(100.0, 12.0));
  dsp.process(inputs, outputs, 1, frame_count, 120.0, 120.0, true, 1.0F,
              PyShiftDelay::PitchMode::Tape);
  double tape_early_energy = 0.0;
  for (std::size_t index = 85 * 48; index < 115 * 48; ++index) {
    tape_early_energy += std::abs(output[index]);
  }
  require(tape_early_energy > 0.1,
          "tape mode moves a one-octave-up echo earlier");
}

void testBeatTimingUsesSelectedTempo() {
  PyShiftDelay::DelayPlan plan;
  plan.tap_count = 1;
  plan.taps[0] = {0.5, PyShiftDelay::TimeUnit::Beats, 0.0, 0.0, 1.0};
  constexpr double sample_rate = 48000.0;
  constexpr std::size_t frame_count = 24001;
  std::array<float, frame_count> input{};
  std::array<float, frame_count> output{};
  input[0] = 1.0F;
  const float* inputs[] = {input.data()};
  float* outputs[] = {output.data()};
  PyShiftDelay::PitchDelayDsp dsp;
  require(dsp.prepare(sample_rate), "DSP should prepare for beat timing");
  dsp.setPlan(plan);
  dsp.process(inputs, outputs, 1, frame_count, 120.0, 90.0, true, 1.0F,
              PyShiftDelay::PitchMode::Independent);
  require(std::abs(output[12000] - 1.0F) < 1e-4F,
          "half a beat at 120 BPM should be 250 ms");
}

void testVstValidationSampleRates() {
  PyShiftDelay::PitchDelayDsp dsp;
  require(dsp.prepare(1234.568),
          "the VST validator's low positive sample rate should be accepted");
  require(dsp.prepare(1234567.8),
          "the VST validator's high sample rate should be accepted");
}

void testPitchShifterRaisesSine() {
  constexpr double sample_rate = 48000.0;
  constexpr std::size_t frame_count = 48000;
  constexpr double input_hz = 220.0;
  std::vector<float> input(frame_count);
  std::vector<float> output(frame_count);
  for (std::size_t index = 0; index < frame_count; ++index) {
    input[index] = static_cast<float>(
        std::sin(2.0 * 3.14159265358979323846 * input_hz * index /
                 sample_rate));
  }
  const float* inputs[] = {input.data()};
  float* outputs[] = {output.data()};
  PyShiftDelay::PitchDelayDsp dsp;
  require(dsp.prepare(sample_rate), "DSP should prepare for pitch-shift test");
  dsp.setPlan(impulsePlan(100.0, 12.0));
  dsp.process(inputs, outputs, 1, frame_count, 120.0, 120.0, true, 1.0F,
              PyShiftDelay::PitchMode::Independent);

  double energy_220 = 0.0;
  double cosine_220 = 0.0;
  double energy_440 = 0.0;
  double cosine_440 = 0.0;
  constexpr std::size_t start = 12000;
  constexpr std::size_t end = 36000;
  for (std::size_t index = start; index < end; ++index) {
    const double sample = output[index];
    const double phase_220 =
        2.0 * 3.14159265358979323846 * 220.0 * index / sample_rate;
    const double phase_440 =
        2.0 * 3.14159265358979323846 * 440.0 * index / sample_rate;
    energy_220 += sample * std::sin(phase_220);
    cosine_220 += sample * std::cos(phase_220);
    energy_440 += sample * std::sin(phase_440);
    cosine_440 += sample * std::cos(phase_440);
  }
  const double power_220 =
      energy_220 * energy_220 + cosine_220 * cosine_220;
  const double power_440 =
      energy_440 * energy_440 + cosine_440 * cosine_440;
  require(power_440 > power_220 * 9.0,
          "a +12 semitone delay tap should raise 220 Hz toward 440 Hz");
}

}  // namespace

int main() {
  testPythonDelayCommandsCompile();
  testPythonLimitsAndErrors();
  testPythonMathAndLoopsCompile();
  testPythonRandomModuleCompilesAndSeedsRepeatably();
  testSwingAndRatchetCommands();
  testSwingRatchetExampleCompiles();
  testMusicCommandsCreateBeatTaps();
  testMusicSwingRatchetAndWaitCreateTaps();
  testMusicTapProfileSupportsSeededRandomAndRejectsOtherModules();
  testMusicTapExampleCompiles();
  testIndependentAndTapeTiming();
  testBeatTimingUsesSelectedTempo();
  testVstValidationSampleRates();
  testPitchShifterRaisesSine();
  std::cout << "All PyShift Delay tests passed.\n";
  return EXIT_SUCCESS;
}
