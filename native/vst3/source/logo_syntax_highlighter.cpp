#include "logo_syntax_highlighter.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace LogoMidi {
namespace {

using Kind = LogoSyntaxKind;

constexpr std::array<std::string_view, 14> kControlWords = {
    "TO",       "END",     "REPEAT", "IF",       "IFELSE", "WHILE",
    "UNTIL",    "FOREVER", "OUTPUT", "OP",       "STOP",   "MAKE",
    "LOCAL",    "LOCALMAKE"};

constexpr std::array<std::string_view, 21> kMusicCommands = {
    "TEMPO", "WAIT", "VELOCITY", "CHANNEL", "GATE", "REST", "PROGRAM",
    "PITCHBEND", "NOTE", "CHORD", "CC", "STEAL", "EXTEND", "ANTICIPATE",
    "RATCHET", "RATCHETSPACING", "SWING", "SLIDE", "KEY", "DEGREE",
    "RERANDOM"};

constexpr std::array<std::string_view, 54> kGraphicsCommands = {
    "FORWARD", "FD", "BACK", "BK", "LEFT", "LT", "RIGHT", "RT", "HOME",
    "SETPOS", "SETXY", "SETX", "SETY", "SETHEADING", "SETH", "PENUP",
    "PU", "PENDOWN", "PD", "SHOWTURTLE", "ST", "HIDETURTLE", "HT",
    "SETPENCOLOR", "SETPC", "SETSCREENCOLOR", "SETBACKGROUND",
    "SETFLOODCOLOR", "PENSIZE", "SETPENSIZE", "PENNORMAL", "PENERASE",
    "PENREVERSE", "WRAP", "FENCE", "WINDOW", "CLEAN", "CLEARSCREEN", "CS",
    "POLYSTART", "POLYEND", "FILL", "ELLIPSEARC", "LABEL", "LABELSIZE",
    "SETLABELSIZE", "SETLABELFONT", "SETPIXEL", "PIXEL", "TO", "END",
    "REPEAT", "IF", "IFELSE"};

constexpr std::array<std::string_view, 47> kReporters = {
    "REPCOUNT", "PI", "TRUE", "FALSE", "THING", "SUM", "DIFFERENCE",
    "PRODUCT", "QUOTIENT", "REMAINDER", "MODULO", "POWER", "ABS", "INT",
    "ROUND", "SQRT", "SIN", "COS", "TAN", "EXP", "LN", "LOG10", "ARCSIN",
    "ARCCOS", "ARCTAN", "RADARCSIN", "RADARCCOS", "RADARCTAN", "MIN",
    "MAX", "AND", "OR", "NOT", "EQUAL?", "NOTEQUAL?", "LESS?", "GREATER?",
    "WORD", "LIST", "SENTENCE", "SE", "FIRST", "LAST", "ITEM", "COUNT",
    "EMPTY?", "RANDOM"};

constexpr std::array<std::string_view, 10> kMoreReporters = {
    "MEMBER?", "FPUT", "LPUT", "BUTFIRST", "BUTLAST", "PICK", "REVERSE",
    "WORD?", "LIST?", "NUMBER?"};

constexpr std::array<std::string_view, 1> kBooleanReporters = {"BOOLEAN?"};

struct OpenBracket {
  char32_t value;
  std::size_t position;
};

bool is_space(char32_t character) {
  return character == U' ' || character == U'\t' || character == U'\r' ||
         character == U'\n' || character == U'\f' || character == U'\v';
}

bool is_word_character(char32_t character) {
  return (character >= U'a' && character <= U'z') ||
         (character >= U'A' && character <= U'Z') ||
         (character >= U'0' && character <= U'9') || character == U'_' ||
         character == U'?' || character == U'!' || character == U'-';
}

bool is_operator(char32_t character) {
  return character == U'+' || character == U'-' || character == U'*' ||
         character == U'/' || character == U'<' || character == U'>' ||
         character == U'=' || character == U'!';
}

std::size_t number_end(std::u32string_view text, std::size_t start) {
  auto position = start;
  if (position < text.size() &&
      (text[position] == U'+' || text[position] == U'-')) {
    ++position;
  }

  std::size_t digits = 0;
  while (position < text.size() && text[position] >= U'0' &&
         text[position] <= U'9') {
    ++position;
    ++digits;
  }
  if (position < text.size() && text[position] == U'.') {
    ++position;
    while (position < text.size() && text[position] >= U'0' &&
           text[position] <= U'9') {
      ++position;
      ++digits;
    }
  }
  if (digits == 0) {
    return start;
  }

  if (position < text.size() &&
      (text[position] == U'e' || text[position] == U'E')) {
    auto exponent = position + 1;
    if (exponent < text.size() &&
        (text[exponent] == U'+' || text[exponent] == U'-')) {
      ++exponent;
    }
    const auto exponent_start = exponent;
    while (exponent < text.size() && text[exponent] >= U'0' &&
           text[exponent] <= U'9') {
      ++exponent;
    }
    if (exponent != exponent_start) {
      position = exponent;
    }
  }
  return position;
}

template <typename Range>
bool contains(const Range& values, std::string_view word) {
  return std::find(values.begin(), values.end(), word) != values.end();
}

std::string ascii_upper(std::u32string_view word) {
  std::string result;
  result.reserve(word.size());
  for (const auto character : word) {
    if (character > 0x7f) {
      return {};
    }
    result.push_back(
        static_cast<char>(std::toupper(static_cast<unsigned char>(character))));
  }
  return result;
}

Kind classify_word(std::u32string_view token, bool& expect_procedure_name) {
  const auto word = ascii_upper(token);
  if (expect_procedure_name) {
    expect_procedure_name = false;
    return Kind::ProcedureName;
  }
  if (contains(kControlWords, word)) {
    expect_procedure_name = word == "TO";
    return Kind::ControlWord;
  }
  if (contains(kMusicCommands, word)) {
    return Kind::MusicCommand;
  }
  if (contains(kGraphicsCommands, word)) {
    return Kind::GraphicsCommand;
  }
  if (contains(kReporters, word) || contains(kMoreReporters, word) ||
      contains(kBooleanReporters, word)) {
    return Kind::Reporter;
  }
  return Kind::PlainText;
}

std::size_t quoted_text_end(std::u32string_view text, std::size_t start) {
  auto line_end = start + 1;
  while (line_end < text.size() && text[line_end] != U'\n' &&
         text[line_end] != U'\r') {
    ++line_end;
  }

  const auto closing_quote = text.find(U'"', start + 1);
  if (closing_quote != std::u32string_view::npos && closing_quote < line_end) {
    return closing_quote + 1;
  }

  auto end = start + 1;
  while (end < line_end && !is_space(text[end]) && text[end] != U'[' &&
         text[end] != U']' && text[end] != U'(' && text[end] != U')') {
    ++end;
  }
  return end;
}

Kind bracket_kind(std::size_t nesting_depth) {
  switch (nesting_depth % 3) {
    case 0:
      return Kind::BracketLevelOne;
    case 1:
      return Kind::BracketLevelTwo;
    default:
      return Kind::BracketLevelThree;
  }
}

char32_t closing_bracket(char32_t opening) {
  switch (opening) {
    case U'[':
      return U']';
    case U'(':
      return U')';
    default:
      return U'\0';
  }
}

}  // namespace

std::vector<LogoSyntaxSpan> highlight_logo_script(std::u32string_view text) {
  std::vector<LogoSyntaxSpan> spans;
  std::vector<OpenBracket> open_brackets;
  std::vector<std::size_t> unmatched_closes;
  bool expect_procedure_name = false;

  for (std::size_t position = 0; position < text.size();) {
    const auto character = text[position];
    if (is_space(character)) {
      ++position;
      continue;
    }

    if (character == U';') {
      const auto start = position;
      while (position < text.size() && text[position] != U'\n' &&
             text[position] != U'\r') {
        ++position;
      }
      spans.push_back({start, position - start, Kind::Comment});
      expect_procedure_name = false;
      continue;
    }

    if (character == U'"') {
      const auto end = quoted_text_end(text, position);
      spans.push_back({position, end - position, Kind::QuotedText});
      position = end;
      expect_procedure_name = false;
      continue;
    }

    if (character == U'[' || character == U'(') {
      open_brackets.push_back({character, position});
      expect_procedure_name = false;
      ++position;
      continue;
    }

    if (character == U']' || character == U')') {
      if (!open_brackets.empty() &&
          closing_bracket(open_brackets.back().value) == character) {
        const auto opening = open_brackets.back();
        open_brackets.pop_back();
        const auto kind = bracket_kind(open_brackets.size());
        spans.push_back({opening.position, 1, kind});
        spans.push_back({position, 1, kind});
      } else {
        unmatched_closes.push_back(position);
      }
      expect_procedure_name = false;
      ++position;
      continue;
    }

    if (character == U':') {
      const auto start = position++;
      while (position < text.size() && is_word_character(text[position])) {
        ++position;
      }
      spans.push_back({start, position - start, Kind::Variable});
      expect_procedure_name = false;
      continue;
    }

    const auto parsed_number_end = number_end(text, position);
    if (parsed_number_end > position) {
      spans.push_back(
          {position, parsed_number_end - position, Kind::Number});
      position = parsed_number_end;
      expect_procedure_name = false;
      continue;
    }

    const auto token_start = position;
    while (position < text.size() && !is_space(text[position]) &&
           text[position] != U'[' && text[position] != U']' &&
           text[position] != U'(' && text[position] != U')' &&
           text[position] != U';' && text[position] != U'"' &&
           text[position] != U':' && !is_operator(text[position])) {
      ++position;
    }
    if (position == token_start) {
      ++position;
      expect_procedure_name = false;
      continue;
    }

    const auto token = text.substr(token_start, position - token_start);
    const auto kind = classify_word(token, expect_procedure_name);
    if (kind != Kind::PlainText) {
      spans.push_back({token_start, token.size(), kind});
    }
  }

  for (const auto& bracket : open_brackets) {
    spans.push_back({bracket.position, 1, Kind::UnmatchedBracket});
  }
  for (const auto position : unmatched_closes) {
    spans.push_back({position, 1, Kind::UnmatchedBracket});
  }

  std::sort(spans.begin(), spans.end(),
            [](const LogoSyntaxSpan& left, const LogoSyntaxSpan& right) {
              return left.start < right.start;
            });
  return spans;
}

}  // namespace LogoMidi
