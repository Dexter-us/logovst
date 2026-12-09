#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace PikaMidi {

enum class PikaSyntaxKind : std::uint8_t {
  PlainText,
  Keyword,
  Builtin,
  MusicModule,
  MusicFunction,
  MathModule,
  MathFunction,
  Number,
  String,
  Comment,
  Operator,
  BracketLevelOne,
  BracketLevelTwo,
  BracketLevelThree,
  UnmatchedBracket,
};

struct PikaSyntaxSpan {
  std::size_t start = 0;
  std::size_t length = 0;
  PikaSyntaxKind kind = PikaSyntaxKind::PlainText;
};

enum class PikaCommandCategory : std::uint8_t {
  Music,
  Math,
  Python,
};

struct PikaCommandInfo {
  // name is also the text inserted by completion.
  std::string name;
  std::string signature;
  std::string description;
  std::vector<std::string> parameters;
  PikaCommandCategory category = PikaCommandCategory::Music;
};

struct PikaCommandHint {
  std::string signature;
  std::string parameter;
};

std::vector<PikaSyntaxSpan> highlight_python_script(std::u32string_view text);
const std::vector<PikaCommandInfo>& pika_command_catalog();
std::vector<PikaCommandInfo> find_pika_commands(
    std::string_view query, std::size_t maximum_results = 4);
std::optional<PikaCommandHint> pika_command_hint_at(
    std::u32string_view script, std::size_t caret);

}  // namespace PikaMidi
