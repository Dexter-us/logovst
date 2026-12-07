#include "logo_syntax_highlighter.hpp"

#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

void require(bool condition, const char* message) {
  if (!condition) {
    std::cerr << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

bool has_span(std::u32string_view text, std::u32string_view token,
              LogoMidi::LogoSyntaxKind kind) {
  const auto spans = LogoMidi::highlight_logo_script(text);
  for (const auto& span : spans) {
    if (span.kind == kind && span.length == token.size() &&
        text.substr(span.start, span.length) == token) {
      return true;
    }
  }
  return false;
}

void test_token_categories() {
  constexpr std::u32string_view script =
      U"TO ARPEGGIO :ROOT\n"
      U"  NOTE :ROOT 4.1 1.5e-2 ; comment with [ ignored\n"
      U"  LABEL \"A [quoted] label\"\n"
      U"  SETPC [46 190 210]\n"
      U"  SUM 1 2\n"
      U"END";
  require(has_span(script, U"TO", LogoMidi::LogoSyntaxKind::ControlWord),
          "TO should be highlighted as a control word");
  require(has_span(script, U"ARPEGGIO", LogoMidi::LogoSyntaxKind::ProcedureName),
          "procedure names should be highlighted");
  require(has_span(script, U"NOTE", LogoMidi::LogoSyntaxKind::MusicCommand),
          "music commands should be highlighted");
  require(has_span(script, U":ROOT", LogoMidi::LogoSyntaxKind::Variable),
          "variables should be highlighted");
  require(has_span(script, U"4.1", LogoMidi::LogoSyntaxKind::Number),
          "decimal numbers should be highlighted");
  require(has_span(script, U"1.5e-2", LogoMidi::LogoSyntaxKind::Number),
          "scientific-notation numbers should be highlighted");
  require(has_span(script, U"SETPC", LogoMidi::LogoSyntaxKind::GraphicsCommand),
          "graphics commands should be highlighted");
  require(has_span(script, U"SUM", LogoMidi::LogoSyntaxKind::Reporter),
          "reporters should be highlighted");
  require(has_span(script, U"; comment with [ ignored",
                   LogoMidi::LogoSyntaxKind::Comment),
          "comments should be highlighted through the end of the line");
  require(has_span(script, U"\"A [quoted] label\"",
                   LogoMidi::LogoSyntaxKind::QuotedText),
          "quoted strings should be highlighted as one span");
  require(!has_span(script, U"ARPEGGIO",
                    LogoMidi::LogoSyntaxKind::ControlWord),
          "user procedure names should not be mistaken for keywords");
}

void test_only_supported_commands_are_highlighted() {
  constexpr std::u32string_view script = U"SYNC SCALE RUN";
  require(!has_span(script, U"SYNC", LogoMidi::LogoSyntaxKind::MusicCommand),
          "unsupported synchronization commands should stay uncolored");
  require(!has_span(script, U"SCALE", LogoMidi::LogoSyntaxKind::MusicCommand),
          "unsupported scale commands should stay uncolored");
  require(!has_span(script, U"RUN", LogoMidi::LogoSyntaxKind::ControlWord),
          "unsupported command words should stay uncolored");
}

void test_bracket_pair_colors_ignore_comments_and_strings() {
  constexpr std::u32string_view script =
      U"\"[not a block]\" ; ([comment])\n"
      U"[NOTE 60 (SUM 1 2)]";
  const auto spans = LogoMidi::highlight_logo_script(script);
  std::size_t level_one = 0;
  std::size_t level_two = 0;
  std::size_t unmatched = 0;
  for (const auto& span : spans) {
    if (span.kind == LogoMidi::LogoSyntaxKind::BracketLevelOne) {
      ++level_one;
    } else if (span.kind == LogoMidi::LogoSyntaxKind::BracketLevelTwo) {
      ++level_two;
    } else if (span.kind == LogoMidi::LogoSyntaxKind::UnmatchedBracket) {
      ++unmatched;
    }
  }
  require(level_one == 2, "the outer square-bracket pair should be matched");
  require(level_two == 2, "the nested parenthesis pair should be matched");
  require(unmatched == 0, "brackets in strings and comments should be ignored");
}

void test_unmatched_brackets_are_marked() {
  constexpr std::u32string_view script = U"REPEAT 4 [ NOTE 60";
  require(has_span(script, U"[", LogoMidi::LogoSyntaxKind::UnmatchedBracket),
          "an unmatched opening bracket should be marked");
}

}  // namespace

int main() {
  test_token_categories();
  test_only_supported_commands_are_highlighted();
  test_bracket_pair_colors_ignore_comments_and_strings();
  test_unmatched_brackets_are_marked();
  return EXIT_SUCCESS;
}
