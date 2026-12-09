#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace PikaMidi {

inline constexpr std::size_t kMaximumAudioBlockFrames = 4096;

enum class AudioProcessStatus : std::uint8_t {
  kSucceeded,
  kNotPrepared,
  kInvalidBuffer,
  kBlockTooLarge,
  kInvalidSampleRate,
  kScriptError,
  kInstructionLimit,
  kAudioCommandError,
};

struct AudioProcessResult {
  AudioProcessStatus status = AudioProcessStatus::kSucceeded;
  std::uint64_t instruction_count = 0;
  const char* message = "";

  bool succeeded() const noexcept {
    return status == AudioProcessStatus::kSucceeded;
  }
};

// The constructor prepares the Pika program and allocates bounded execution
// storage. process() executes that program once per block and allocates no
// per-sample Python values or buffers. One instance is single-threaded:
// prepare it off the audio thread and call process() serially.
class PreparedAudioScript final {
 public:
  explicit PreparedAudioScript(std::string_view source);
  ~PreparedAudioScript();

  PreparedAudioScript(const PreparedAudioScript&) = delete;
  PreparedAudioScript& operator=(const PreparedAudioScript&) = delete;
  PreparedAudioScript(PreparedAudioScript&&) noexcept;
  PreparedAudioScript& operator=(PreparedAudioScript&&) noexcept;

  bool is_valid() const noexcept;
  const std::string& error() const noexcept;

  AudioProcessResult process(const float* input, float* output,
                             std::size_t frame_count,
                             double sample_rate) noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace PikaMidi
