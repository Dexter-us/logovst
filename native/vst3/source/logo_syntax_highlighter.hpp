#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace LogoMidi {

enum class LogoSyntaxKind : std::uint8_t {
  PlainText,
  ControlWord,
  MusicCommand,
  GraphicsCommand,
  Reporter,
  ProcedureName,
  Variable,
  QuotedText,
  Number,
  Comment,
  BracketLevelOne,
  BracketLevelTwo,
  BracketLevelThree,
  UnmatchedBracket,
};

struct LogoSyntaxSpan {
  std::size_t start = 0;
  std::size_t length = 0;
  LogoSyntaxKind kind = LogoSyntaxKind::ControlWord;
};

std::vector<LogoSyntaxSpan> highlight_logo_script(std::u32string_view text);

}  // namespace LogoMidi
