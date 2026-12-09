#include "pika_music_runtime.hpp"
#include "pika_audio_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace {

using Clock = std::chrono::steady_clock;

struct Benchmark {
  std::string name;
  std::string source;
  std::size_t iterations;
};

double percentile(std::vector<double> samples, double fraction) {
  const auto index = static_cast<std::size_t>(
      fraction * static_cast<double>(samples.size() - 1));
  std::nth_element(samples.begin(), samples.begin() + index, samples.end());
  return samples[index];
}

void run(const Benchmark& benchmark) {
  for (std::size_t warmup = 0; warmup < 5; ++warmup) {
    const auto result = PikaMidi::compileMusicScript(benchmark.source);
    if (!result.succeeded) {
      std::cerr << "Benchmark warm-up failed: " << benchmark.name << ": "
                << result.error << '\n';
      std::exit(1);
    }
  }

  PikaMidi::PreparedMusicScript prepared(benchmark.source);
  if (!prepared.is_valid()) {
    std::cerr << "Benchmark preparation failed: " << benchmark.name << ": "
              << prepared.error() << '\n';
    std::exit(1);
  }

  for (std::size_t warmup = 0; warmup < 5; ++warmup) {
    const auto result = prepared.run();
    if (!result.succeeded) {
      std::cerr << "Prepared benchmark warm-up failed: " << benchmark.name
                << ": " << result.error << '\n';
      std::exit(1);
    }
  }

  std::vector<double> compile_and_run_microseconds;
  std::vector<double> prepared_run_microseconds;
  compile_and_run_microseconds.reserve(benchmark.iterations);
  prepared_run_microseconds.reserve(benchmark.iterations);
  std::size_t event_count = 0;
  std::uint64_t instruction_count = 0;

  for (std::size_t iteration = 0; iteration < benchmark.iterations;
       ++iteration) {
    const auto start = Clock::now();
    const auto compiled_result =
        PikaMidi::compileMusicScript(benchmark.source);
    const auto end = Clock::now();
    if (!compiled_result.succeeded) {
      std::cerr << "Benchmark failed: " << benchmark.name << ": "
                << compiled_result.error << '\n';
      std::exit(1);
    }
    compile_and_run_microseconds.push_back(
        std::chrono::duration<double, std::micro>(end - start).count());

    const auto prepared_start = Clock::now();
    const auto prepared_result = prepared.run();
    const auto prepared_end = Clock::now();
    if (!prepared_result.succeeded) {
      std::cerr << "Prepared benchmark failed: " << benchmark.name << ": "
                << prepared_result.error << '\n';
      std::exit(1);
    }
    prepared_run_microseconds.push_back(
        std::chrono::duration<double, std::micro>(prepared_end -
                                                  prepared_start)
            .count());
    event_count = prepared_result.plan.events.size();
    instruction_count = prepared_result.instruction_count;
  }

  const auto compile_total =
      std::accumulate(compile_and_run_microseconds.begin(),
                      compile_and_run_microseconds.end(), 0.0);
  const auto prepared_total =
      std::accumulate(prepared_run_microseconds.begin(),
                      prepared_run_microseconds.end(), 0.0);
  std::cout << benchmark.name << ": events=" << event_count
            << " instructions=" << instruction_count
            << " compile_run_mean_us="
            << compile_total / compile_and_run_microseconds.size()
            << " compile_run_p50_us="
            << percentile(compile_and_run_microseconds, 0.50)
            << " prepared_run_mean_us="
            << prepared_total / prepared_run_microseconds.size()
            << " prepared_run_p50_us="
            << percentile(prepared_run_microseconds, 0.50)
            << " prepared_run_p95_us="
            << percentile(prepared_run_microseconds, 0.95) << '\n';
}

void run_audio_block_benchmark(std::size_t block_size,
                               std::size_t iterations) {
  const auto block_text = std::to_string(block_size);
  const std::string scalar_source =
      "import math\n"
      "import audio\n"
      "total = 0.0\n"
      "for sample in range(" +
      block_text +
      "):\n"
      "    total = total + math.sin(sample * 0.013)\n"
      "audio.offset(total * 0.0)\n";
  const std::string block_source =
      "import audio\n"
      "audio.sine_mix(440.0, 0.1)\n";

  const auto scalar_prepare_start = Clock::now();
  PikaMidi::PreparedAudioScript scalar_script(scalar_source);
  const auto scalar_prepare_end = Clock::now();
  if (!scalar_script.is_valid()) {
    std::cerr << "Scalar audio benchmark preparation failed: "
              << scalar_script.error() << '\n';
    std::exit(1);
  }

  const auto block_prepare_start = Clock::now();
  PikaMidi::PreparedAudioScript block_script(block_source);
  const auto block_prepare_end = Clock::now();
  if (!block_script.is_valid()) {
    std::cerr << "Block audio benchmark preparation failed: "
              << block_script.error() << '\n';
    std::exit(1);
  }

  std::vector<float> input(block_size, 0.0f);
  std::vector<float> output(block_size, 0.0f);
  for (std::size_t warmup = 0; warmup < 5; ++warmup) {
    const auto scalar_result = scalar_script.process(
        input.data(), output.data(), block_size, 48000.0);
    const auto block_result = block_script.process(
        input.data(), output.data(), block_size, 48000.0);
    if (!scalar_result.succeeded() || !block_result.succeeded()) {
      std::cerr << "Audio block benchmark warm-up failed.\n";
      std::exit(1);
    }
  }

  std::vector<double> scalar_times;
  std::vector<double> block_times;
  scalar_times.reserve(iterations);
  block_times.reserve(iterations);
  std::uint64_t scalar_instructions = 0;
  std::uint64_t block_instructions = 0;
  for (std::size_t iteration = 0; iteration < iterations; ++iteration) {
    const auto scalar_start = Clock::now();
    const auto scalar_result = scalar_script.process(
        input.data(), output.data(), block_size, 48000.0);
    const auto scalar_end = Clock::now();
    if (!scalar_result.succeeded()) {
      std::cerr << "Scalar audio benchmark failed: " << scalar_result.message
                << '\n';
      std::exit(1);
    }
    scalar_times.push_back(
        std::chrono::duration<double, std::micro>(scalar_end - scalar_start)
            .count());
    scalar_instructions = scalar_result.instruction_count;

    const auto block_start = Clock::now();
    const auto block_result = block_script.process(
        input.data(), output.data(), block_size, 48000.0);
    const auto block_end = Clock::now();
    if (!block_result.succeeded()) {
      std::cerr << "Native block benchmark failed: " << block_result.message
                << '\n';
      std::exit(1);
    }
    block_times.push_back(
        std::chrono::duration<double, std::micro>(block_end - block_start)
            .count());
    block_instructions = block_result.instruction_count;
  }

  const auto scalar_prepare_us =
      std::chrono::duration<double, std::micro>(scalar_prepare_end -
                                                scalar_prepare_start)
          .count();
  const auto block_prepare_us =
      std::chrono::duration<double, std::micro>(block_prepare_end -
                                                block_prepare_start)
          .count();
  std::cout << "audio-math-" << block_size << "-frames"
            << ": scalar_prepare_us=" << scalar_prepare_us
            << " scalar_instructions=" << scalar_instructions
            << " scalar_p50_us=" << percentile(scalar_times, 0.50)
            << " native_prepare_us=" << block_prepare_us
            << " native_instructions=" << block_instructions
            << " native_p50_us=" << percentile(block_times, 0.50)
            << " native_p95_us=" << percentile(block_times, 0.95) << '\n';
}

}  // namespace

int main() {
  std::vector<Benchmark> benchmarks = {
      {"one-note", "import music\nmusic.note(60, 0.25)\n", 200},
      {"math-and-loop",
       "import math\n"
       "import music\n"
       "for step in range(8):\n"
       "    pitch = 48 + step + int(math.sin(step) * 2)\n"
       "    music.note(pitch, 0.25)\n",
       200},
      {"dense-512-notes",
       "import music\n"
       "for step in range(512):\n"
       "    music.note(36 + (step % 12), 0.0625)\n",
       100},
  };
  for (const auto& benchmark : benchmarks) {
    run(benchmark);
  }
  run_audio_block_benchmark(64, 200);
  run_audio_block_benchmark(128, 200);
  run_audio_block_benchmark(256, 150);
  run_audio_block_benchmark(512, 100);
  run_audio_block_benchmark(1024, 50);
  return 0;
}
