#include "pika_editor_assistance.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <utility>
#include <vector>

namespace PikaMidi {
namespace {

using SyntaxKind = PikaSyntaxKind;

constexpr std::array<std::string_view, 35> kPythonKeywords = {
    "and", "as", "assert", "async", "await", "break", "class", "continue",
    "def", "del", "elif", "else", "except", "False", "finally", "for",
    "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
    "not", "or", "pass", "raise", "return", "True", "try", "while",
    "with", "yield", "None"};

constexpr std::array<std::string_view, 13> kPythonBuiltins = {
    "abs", "bool", "dict", "enumerate", "float", "int", "len", "list",
    "max", "min", "print", "range", "sum"};

struct OpenBracket {
  char32_t value;
  std::size_t position;
};

bool is_ascii_letter(char32_t character) {
  return (character >= U'a' && character <= U'z') ||
         (character >= U'A' && character <= U'Z');
}

bool is_identifier_start(char32_t character) {
  return is_ascii_letter(character) || character == U'_';
}

bool is_identifier_character(char32_t character) {
  return is_identifier_start(character) ||
         (character >= U'0' && character <= U'9');
}

bool is_digit(char32_t character) {
  return character >= U'0' && character <= U'9';
}

std::string ascii_lower(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (const auto character : text) {
    result.push_back(
        static_cast<char>(std::tolower(static_cast<unsigned char>(character))));
  }
  return result;
}

std::string ascii_string(std::u32string_view text) {
  std::string result;
  result.reserve(text.size());
  for (const auto character : text) {
    if (character > 0x7f) {
      return {};
    }
    result.push_back(static_cast<char>(character));
  }
  return result;
}

template <typename Range>
bool contains(const Range& values, std::string_view value) {
  return std::find(values.begin(), values.end(), value) != values.end();
}

std::size_t skip_string(std::u32string_view text, std::size_t position) {
  const auto quote = text[position];
  const bool triple = position + 2 < text.size() &&
                      text[position + 1] == quote &&
                      text[position + 2] == quote;
  const auto delimiter_length = triple ? std::size_t{3} : std::size_t{1};
  auto cursor = position + delimiter_length;
  while (cursor < text.size()) {
    if (text[cursor] == U'\\') {
      cursor = std::min(cursor + 2, text.size());
      continue;
    }
    if (text[cursor] == quote) {
      if (!triple) {
        return cursor + 1;
      }
      if (cursor + 2 < text.size() && text[cursor + 1] == quote &&
          text[cursor + 2] == quote) {
        return cursor + 3;
      }
    }
    ++cursor;
  }
  return text.size();
}

std::size_t number_end(std::u32string_view text, std::size_t position) {
  auto cursor = position;
  bool has_digits = false;

  while (cursor < text.size() &&
         (is_digit(text[cursor]) || text[cursor] == U'_')) {
    has_digits = has_digits || is_digit(text[cursor]);
    ++cursor;
  }
  if (cursor < text.size() && text[cursor] == U'.') {
    ++cursor;
    while (cursor < text.size() &&
           (is_digit(text[cursor]) || text[cursor] == U'_')) {
      has_digits = has_digits || is_digit(text[cursor]);
      ++cursor;
    }
  }
  if (!has_digits) {
    return position;
  }

  if (cursor < text.size() && (text[cursor] == U'e' || text[cursor] == U'E')) {
    auto exponent = cursor + 1;
    if (exponent < text.size() &&
        (text[exponent] == U'+' || text[exponent] == U'-')) {
      ++exponent;
    }
    const auto exponent_start = exponent;
    while (exponent < text.size() &&
           (is_digit(text[exponent]) || text[exponent] == U'_')) {
      ++exponent;
    }
    if (exponent > exponent_start) {
      cursor = exponent;
    }
  }
  return cursor;
}

SyntaxKind bracket_kind(std::size_t depth) {
  switch (depth % 3) {
    case 0:
      return SyntaxKind::BracketLevelOne;
    case 1:
      return SyntaxKind::BracketLevelTwo;
    default:
      return SyntaxKind::BracketLevelThree;
  }
}

char32_t matching_open(char32_t closing) {
  switch (closing) {
    case U')':
      return U'(';
    case U']':
      return U'[';
    case U'}':
      return U'{';
    default:
      return U'\0';
  }
}

std::string function_name_before(std::u32string_view script,
                                 std::size_t opening_position) {
  auto start = opening_position;
  while (start > 0 &&
         (is_identifier_character(script[start - 1]) ||
          script[start - 1] == U'.')) {
    --start;
  }
  return ascii_string(script.substr(start, opening_position - start));
}

const PikaCommandInfo* find_command(std::string_view name) {
  const auto& commands = pika_command_catalog();
  const auto found =
      std::find_if(commands.begin(), commands.end(),
                   [&](const PikaCommandInfo& command) {
                     return command.name == name;
                   });
  return found == commands.end() ? nullptr : &*found;
}

}  // namespace

std::vector<PikaSyntaxSpan> highlight_python_script(std::u32string_view text) {
  std::vector<PikaSyntaxSpan> spans;
  std::vector<OpenBracket> brackets;
  const auto add_span = [&](std::size_t start, std::size_t length,
                            SyntaxKind kind) {
    if (length > 0) {
      spans.push_back({start, length, kind});
    }
  };

  for (std::size_t position = 0; position < text.size();) {
    const auto character = text[position];
    if (character == U'#') {
      const auto start = position;
      while (position < text.size() && text[position] != U'\n' &&
             text[position] != U'\r') {
        ++position;
      }
      add_span(start, position - start, SyntaxKind::Comment);
      continue;
    }

    if (character == U'\'' || character == U'"') {
      const auto end = skip_string(text, position);
      add_span(position, end - position, SyntaxKind::String);
      position = end;
      continue;
    }

    if (is_digit(character) ||
        (character == U'.' && position + 1 < text.size() &&
         is_digit(text[position + 1]))) {
      const auto end = number_end(text, position);
      if (end > position) {
        add_span(position, end - position, SyntaxKind::Number);
        position = end;
        continue;
      }
    }

    if (is_identifier_start(character)) {
      const auto start = position++;
      while (position < text.size() &&
             is_identifier_character(text[position])) {
        ++position;
      }
      const auto identifier = ascii_string(text.substr(start, position - start));
      auto kind = SyntaxKind::PlainText;
      if (contains(kPythonKeywords, identifier)) {
        kind = SyntaxKind::Keyword;
      } else if (contains(kPythonBuiltins, identifier)) {
        kind = SyntaxKind::Builtin;
      } else if (identifier == "music" && position < text.size() &&
                 text[position] == U'.') {
        kind = SyntaxKind::MusicModule;
      } else if (identifier == "math" && position < text.size() &&
                 text[position] == U'.') {
        kind = SyntaxKind::MathModule;
      } else if (start > 0 && text[start - 1] == U'.') {
        const auto qualified_name = function_name_before(text, start);
        if (qualified_name.rfind("music.", 0) == 0) {
          kind = SyntaxKind::MusicFunction;
        } else if (qualified_name.rfind("math.", 0) == 0) {
          kind = SyntaxKind::MathFunction;
        }
      }
      add_span(start, position - start, kind);
      continue;
    }

    if (character == U'(' || character == U'[' || character == U'{') {
      brackets.push_back({character, position});
      add_span(position, 1, bracket_kind(brackets.size() - 1));
      ++position;
      continue;
    }

    if (character == U')' || character == U']' || character == U'}') {
      if (!brackets.empty() && brackets.back().value == matching_open(character)) {
        const auto open = brackets.back();
        const auto kind = bracket_kind(brackets.size() - 1);
        brackets.pop_back();
        add_span(open.position, 1, kind);
        add_span(position, 1, kind);
      } else {
        add_span(position, 1, SyntaxKind::UnmatchedBracket);
      }
      ++position;
      continue;
    }

    if (character == U'+' || character == U'-' || character == U'*' ||
        character == U'/' || character == U'%' || character == U'=' ||
        character == U'<' || character == U'>' || character == U'!') {
      const auto start = position++;
      if (position < text.size() &&
          (text[position] == U'=' ||
           (character == U'*' && text[position] == U'*') ||
           (character == U'/' && text[position] == U'/'))) {
        ++position;
      }
      add_span(start, position - start, SyntaxKind::Operator);
      continue;
    }

    ++position;
  }

  for (const auto& open : brackets) {
    add_span(open.position, 1, SyntaxKind::UnmatchedBracket);
  }
  std::sort(spans.begin(), spans.end(),
            [](const PikaSyntaxSpan& left, const PikaSyntaxSpan& right) {
              return left.start < right.start;
            });
  return spans;
}

const std::vector<PikaCommandInfo>& pika_command_catalog() {
  static const std::vector<PikaCommandInfo> commands = {
      {"music.tempo", "music.tempo(bpm)",
       "Set the script tempo in beats per minute.", {"bpm — beats per minute"},
       PikaCommandCategory::Music},
      {"music.channel", "music.channel(channel)",
       "Select MIDI channel 1–16.", {"channel — MIDI channel"},
       PikaCommandCategory::Music},
      {"music.velocity", "music.velocity(value)",
       "Set MIDI note velocity from 1 to 127.", {"value — velocity"},
       PikaCommandCategory::Music},
      {"music.gate", "music.gate(fraction)",
       "Set note length as a fraction of each duration.",
       {"fraction — note length from 0 to 1"}, PikaCommandCategory::Music},
      {"music.note", "music.note(pitch, beats)",
       "Play one MIDI pitch for a beat duration.",
       {"pitch — MIDI note 0–127", "beats — duration in beats"},
       PikaCommandCategory::Music},
      {"music.chord", "music.chord(pitches, beats)",
       "Play a list or tuple of pitches together.",
       {"pitches — MIDI notes", "beats — duration in beats"},
       PikaCommandCategory::Music},
      {"music.rest", "music.rest(beats)",
       "Advance the timeline without playing a note.",
       {"beats — rest duration"}, PikaCommandCategory::Music},
      {"music.wait", "music.wait(ticks)",
       "Wait in 1/60-second ticks, using the selected WAIT timing mode.",
       {"ticks — Logo timing ticks"}, PikaCommandCategory::Music},
      {"music.steal", "music.steal(beats)",
       "Lengthen the previous note without moving the timeline cursor.",
       {"beats — extra release time"}, PikaCommandCategory::Music},
      {"music.extend", "music.extend(beats)",
       "Lengthen the previous note and advance the timeline cursor.",
       {"beats — extra timeline time"}, PikaCommandCategory::Music},
      {"music.anticipate", "music.anticipate(beats)",
       "Start the next note early without moving the cursor.",
       {"beats — early start amount"}, PikaCommandCategory::Music},
      {"music.control_change", "music.control_change(controller, value)",
       "Send a MIDI control-change message.",
       {"controller — MIDI controller number", "value — controller value"},
       PikaCommandCategory::Music},
      {"music.program_change", "music.program_change(program)",
       "Send a MIDI program change.",
       {"program — MIDI program number"}, PikaCommandCategory::Music},
      {"music.pitch_bend", "music.pitch_bend(value)",
       "Send a 14-bit pitch bend; 8192 is centered.",
       {"value — pitch bend from 0 to 16383"}, PikaCommandCategory::Music},
      {"music.slide", "music.slide(start_pitch, end_pitch, beats)",
       "Play a held note with a timed pitch-bend ramp.",
       {"start_pitch — starting MIDI note", "end_pitch — ending MIDI note",
        "beats — slide duration"},
       PikaCommandCategory::Music},
      {"music.ratchet", "music.ratchet(density)",
       "Repeat the next note using the requested hit density.",
       {"density — hit count, including a fractional part"},
       PikaCommandCategory::Music},
      {"music.ratchet_spacing", "music.ratchet_spacing(density)",
       "Space the next note's hits using a fractional subdivision.",
       {"density — spacing subdivision"}, PikaCommandCategory::Music},
      {"music.swing", "music.swing(percent)",
       "Set the eighth-note swing ratio from 50 to 75.",
       {"percent — swing amount"}, PikaCommandCategory::Music},
      {"math.pi", "math.pi", "The value of π.", {}, PikaCommandCategory::Math},
      {"math.ceil", "math.ceil(x)", "Round a number upward.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.fabs", "math.fabs(x)", "Return the absolute value.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.floor", "math.floor(x)", "Round a number downward.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.fmod", "math.fmod(x, y)", "Return the remainder of x divided by y.",
       {"x — dividend", "y — divisor"}, PikaCommandCategory::Math},
      {"math.remainder", "math.remainder(x, y)",
       "Return the IEEE remainder of x divided by y.",
       {"x — dividend", "y — divisor"}, PikaCommandCategory::Math},
      {"math.trunc", "math.trunc(x)", "Remove the fractional part.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.exp", "math.exp(x)", "Return e raised to x.", {"x — exponent"},
       PikaCommandCategory::Math},
      {"math.log", "math.log(x)", "Return the natural logarithm.",
       {"x — positive number"}, PikaCommandCategory::Math},
      {"math.log2", "math.log2(x)", "Return the base-2 logarithm.",
       {"x — positive number"}, PikaCommandCategory::Math},
      {"math.log10", "math.log10(x)", "Return the base-10 logarithm.",
       {"x — positive number"}, PikaCommandCategory::Math},
      {"math.pow", "math.pow(x, y)", "Raise x to the power y.",
       {"x — base", "y — exponent"}, PikaCommandCategory::Math},
      {"math.sqrt", "math.sqrt(x)", "Return the square root of x.",
       {"x — non-negative number"}, PikaCommandCategory::Math},
      {"math.acos", "math.acos(x)", "Return the inverse cosine in radians.",
       {"x — value from −1 to 1"}, PikaCommandCategory::Math},
      {"math.asin", "math.asin(x)", "Return the inverse sine in radians.",
       {"x — value from −1 to 1"}, PikaCommandCategory::Math},
      {"math.atan", "math.atan(x)", "Return the inverse tangent in radians.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.atan2", "math.atan2(y, x)", "Return the angle to point (x, y).",
       {"y — vertical coordinate", "x — horizontal coordinate"},
       PikaCommandCategory::Math},
      {"math.cos", "math.cos(x)", "Return the cosine of x in radians.",
       {"x — angle in radians"}, PikaCommandCategory::Math},
      {"math.sin", "math.sin(x)", "Return the sine of x in radians.",
       {"x — angle in radians"}, PikaCommandCategory::Math},
      {"math.tan", "math.tan(x)", "Return the tangent of x in radians.",
       {"x — angle in radians"}, PikaCommandCategory::Math},
      {"math.degrees", "math.degrees(x)", "Convert radians to degrees.",
       {"x — angle in radians"}, PikaCommandCategory::Math},
      {"math.radians", "math.radians(x)", "Convert degrees to radians.",
       {"x — angle in degrees"}, PikaCommandCategory::Math},
      {"math.cosh", "math.cosh(x)", "Return the hyperbolic cosine.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.sinh", "math.sinh(x)", "Return the hyperbolic sine.",
       {"x — number"}, PikaCommandCategory::Math},
      {"math.tanh", "math.tanh(x)", "Return the hyperbolic tangent.",
       {"x — number"}, PikaCommandCategory::Math},
      {"for", "for item in range(count):",
       "Repeat a block for each value in a sequence.", {},
       PikaCommandCategory::Python},
      {"if", "if condition:",
       "Run an indented block when a condition is true.", {},
       PikaCommandCategory::Python},
      {"else", "else:", "Provide the alternate branch of an if statement.", {},
       PikaCommandCategory::Python},
      {"while", "while condition:",
       "Repeat an indented block while a condition is true.", {},
       PikaCommandCategory::Python},
      {"def", "def name(parameters):", "Define a reusable Python function.", {},
       PikaCommandCategory::Python},
      {"return", "return value", "Return a value from a function.", {},
       PikaCommandCategory::Python},
      {"import", "import module", "Make a module available to the script.", {},
       PikaCommandCategory::Python},
      {"range", "range(stop) or range(start, stop[, step])",
       "Generate integer values for a for loop.", {},
       PikaCommandCategory::Python},
      {"True", "True", "The Python true value.", {}, PikaCommandCategory::Python},
      {"False", "False", "The Python false value.", {},
       PikaCommandCategory::Python},
      {"None", "None", "The Python value meaning no value.", {},
       PikaCommandCategory::Python},
  };
  return commands;
}

std::vector<PikaCommandInfo> find_pika_commands(
    std::string_view query, std::size_t maximum_results) {
  std::vector<PikaCommandInfo> results;
  if (maximum_results == 0) {
    return results;
  }
  const auto normalized = ascii_lower(query);
  for (const auto& command : pika_command_catalog()) {
    const auto name = ascii_lower(command.name);
    const auto signature = ascii_lower(command.signature);
    if (normalized.empty() || name.find(normalized) != std::string::npos ||
        signature.find(normalized) != std::string::npos) {
      results.push_back(command);
      if (results.size() == maximum_results) {
        break;
      }
    }
  }
  return results;
}

std::optional<PikaCommandHint> pika_command_hint_at(
    std::u32string_view script, std::size_t caret) {
  caret = std::min(caret, script.size());
  struct Delimiter {
    char32_t value;
    std::size_t position;
    std::size_t comma_count = 0;
  };
  std::vector<Delimiter> delimiters;
  for (std::size_t position = 0; position < caret;) {
    const auto character = script[position];
    if (character == U'#') {
      while (position < caret && script[position] != U'\n' &&
             script[position] != U'\r') {
        ++position;
      }
      continue;
    }
    if (character == U'\'' || character == U'"') {
      const auto string_end = skip_string(script, position);
      if (string_end > caret) {
        return std::nullopt;
      }
      position = string_end;
      continue;
    }
    if (character == U'(' || character == U'[' || character == U'{') {
      delimiters.push_back({character, position, 0});
      ++position;
      continue;
    }
    if (character == U')' || character == U']' || character == U'}') {
      const auto open = matching_open(character);
      if (!delimiters.empty() && delimiters.back().value == open) {
        delimiters.pop_back();
      }
      ++position;
      continue;
    }
    if (character == U',' && !delimiters.empty() &&
        delimiters.back().value == U'(') {
      ++delimiters.back().comma_count;
    }
    ++position;
  }

  const auto call = std::find_if(
      delimiters.rbegin(), delimiters.rend(),
      [](const Delimiter& delimiter) { return delimiter.value == U'('; });
  if (call == delimiters.rend()) {
    return std::nullopt;
  }
  const auto name = function_name_before(script, call->position);
  const auto* command = find_command(name);
  if (command == nullptr || command->parameters.empty() ||
      call->comma_count >= command->parameters.size()) {
    return std::nullopt;
  }
  return PikaCommandHint{command->signature,
                         command->parameters[call->comma_count]};
}

}  // namespace PikaMidi
