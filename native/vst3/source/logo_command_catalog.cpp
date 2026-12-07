#include "logo_command_catalog.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>
#include <unordered_set>

namespace LogoMidi {
namespace {

std::string uppercase(std::string_view value) {
  std::string result;
  result.reserve(value.size());
  for (const auto character : value) {
    result.push_back(
        static_cast<char>(std::toupper(static_cast<unsigned char>(character))));
  }
  return result;
}

bool is_space(char32_t value) {
  return value == U' ' || value == U'\t' || value == U'\r' ||
         value == U'\n';
}

bool is_word_character(char32_t value) {
  return (value >= U'a' && value <= U'z') ||
         (value >= U'A' && value <= U'Z') ||
         (value >= U'0' && value <= U'9') || value == U'_' ||
         value == U'?' || value == U'!' || value == U'-';
}

std::string uppercase_ascii(std::u32string_view value) {
  std::string result;
  result.reserve(value.size());
  for (const auto character : value) {
    if (character > 0x7f) {
      return {};
    }
    result.push_back(
        static_cast<char>(std::toupper(static_cast<unsigned char>(character))));
  }
  return result;
}

std::vector<LogoCommandInfo> procedures_from_script(std::string_view script) {
  std::vector<LogoCommandInfo> procedures;
  std::istringstream input{std::string(script)};
  std::string line;
  while (std::getline(input, line)) {
    const auto comment = line.find(';');
    if (comment != std::string::npos) {
      line.resize(comment);
    }
    std::istringstream tokens(line);
    std::string marker;
    std::string name;
    if (!(tokens >> marker >> name) || uppercase(marker) != "TO") {
      continue;
    }

    name = uppercase(name);
    std::string signature = name;
    std::string parameter;
    while (tokens >> parameter) {
      if (!parameter.empty() && parameter.front() == ':') {
        signature += " " + parameter;
      }
    }
    procedures.push_back(
        {name, std::move(signature),
         "User-defined procedure in this script.",
         LogoCommandCategory::Procedure});
  }
  return procedures;
}

const LogoCommandInfo* find_builtin(std::string_view name) {
  const auto normalized = uppercase(name);
  const auto& commands = logo_command_catalog();
  const auto found = std::find_if(
      commands.begin(), commands.end(), [&](const LogoCommandInfo& command) {
        return command.name == normalized;
      });
  return found == commands.end() ? nullptr : &*found;
}

std::optional<LogoCommandInfo> find_procedure(std::string_view script,
                                              std::string_view name) {
  const auto normalized = uppercase(name);
  for (auto& procedure : procedures_from_script(script)) {
    if (procedure.name == normalized) {
      return procedure;
    }
  }
  return std::nullopt;
}

}  // namespace

const std::vector<LogoCommandInfo>& logo_command_catalog() {
  static const std::vector<LogoCommandInfo> commands = [] {
    std::vector<LogoCommandInfo> result;
    const auto add = [&](const char* name, const char* signature,
                         const char* description,
                         LogoCommandCategory category) {
      result.push_back({name, signature, description, category});
    };

    add("NOTE", "NOTE pitch beats", "Play one MIDI pitch for a beat duration.",
        LogoCommandCategory::Music);
    add("CHORD", "CHORD [pitches] beats",
        "Play a list of MIDI pitches together.", LogoCommandCategory::Music);
    add("TEMPO", "TEMPO bpm", "Set the script tempo in beats per minute.",
        LogoCommandCategory::Music);
    add("WAIT", "WAIT ticks", "Wait in Logo's 1/60-second ticks.",
        LogoCommandCategory::Music);
    add("REST", "REST beats", "Advance the timeline without a note.",
        LogoCommandCategory::Music);
    add("VELOCITY", "VELOCITY value", "Set MIDI note velocity (1-127).",
        LogoCommandCategory::Music);
    add("CHANNEL", "CHANNEL value", "Select MIDI channel 1-16.",
        LogoCommandCategory::Music);
    add("GATE", "GATE fraction", "Set note length as a fraction of duration.",
        LogoCommandCategory::Music);
    add("PROGRAM", "PROGRAM value", "Send a MIDI program change (0-127).",
        LogoCommandCategory::Music);
    add("PITCHBEND", "PITCHBEND value",
        "Send a 14-bit pitch-bend value; 8192 is centered.",
        LogoCommandCategory::Music);
    add("CC", "CC controller value", "Send a MIDI control-change event.",
        LogoCommandCategory::Music);
    add("STEAL", "STEAL beats",
        "Lengthen the previous release without moving the timeline cursor.",
        LogoCommandCategory::Music);
    add("EXTEND", "EXTEND beats",
        "Lengthen the previous release and advance the cursor.",
        LogoCommandCategory::Music);
    add("ANTICIPATE", "ANTICIPATE beats",
        "Start the next note early without moving the cursor.",
        LogoCommandCategory::Music);
    add("RATCHET", "RATCHET density",
        "Repeat the next note or chord using the requested hit density.",
        LogoCommandCategory::Music);
    add("RATCHETSPACING", "RATCHETSPACING density",
        "Space the next note's hits by a fractional subdivision.",
        LogoCommandCategory::Music);
    add("SWING", "SWING percent", "Set the eighth-note swing ratio (50-75).",
        LogoCommandCategory::Music);
    add("SLIDE", "SLIDE start end beats",
        "Play a held note with a timed pitch-bend ramp.",
        LogoCommandCategory::Music);
    add("KEY", "KEY tonic mode", "Set the key and MAJOR or MINOR scale.",
        LogoCommandCategory::Music);
    add("DEGREE", "DEGREE number",
        "Report the MIDI pitch for a scale degree.",
        LogoCommandCategory::Reporter);
    add("RERANDOM", "RERANDOM [seed]",
        "Reset the random sequence, optionally with a repeatable seed.",
        LogoCommandCategory::Music);

    add("FORWARD", "FORWARD distance", "Move the turtle forward.",
        LogoCommandCategory::Graphics);
    add("FD", "FD distance", "Move the turtle forward.",
        LogoCommandCategory::Graphics);
    add("BACK", "BACK distance", "Move the turtle backward.",
        LogoCommandCategory::Graphics);
    add("BK", "BK distance", "Move the turtle backward.",
        LogoCommandCategory::Graphics);
    add("LEFT", "LEFT degrees", "Turn the turtle left.",
        LogoCommandCategory::Graphics);
    add("LT", "LT degrees", "Turn the turtle left.",
        LogoCommandCategory::Graphics);
    add("RIGHT", "RIGHT degrees", "Turn the turtle right.",
        LogoCommandCategory::Graphics);
    add("RT", "RT degrees", "Turn the turtle right.",
        LogoCommandCategory::Graphics);
    add("HOME", "HOME", "Return the turtle to the canvas origin.",
        LogoCommandCategory::Graphics);
    add("SETPOS", "SETPOS [x y]", "Set the turtle position.",
        LogoCommandCategory::Graphics);
    add("SETXY", "SETXY x y", "Set the turtle position.",
        LogoCommandCategory::Graphics);
    add("SETX", "SETX x", "Set the turtle's horizontal position.",
        LogoCommandCategory::Graphics);
    add("SETY", "SETY y", "Set the turtle's vertical position.",
        LogoCommandCategory::Graphics);
    add("SETHEADING", "SETHEADING degrees", "Set the turtle's heading.",
        LogoCommandCategory::Graphics);
    add("SETH", "SETH degrees", "Set the turtle's heading.",
        LogoCommandCategory::Graphics);
    add("PENUP", "PENUP", "Move without drawing.",
        LogoCommandCategory::Graphics);
    add("PU", "PU", "Move without drawing.", LogoCommandCategory::Graphics);
    add("PENDOWN", "PENDOWN", "Draw while moving.",
        LogoCommandCategory::Graphics);
    add("PD", "PD", "Draw while moving.", LogoCommandCategory::Graphics);
    add("SHOWTURTLE", "SHOWTURTLE", "Show the turtle cursor.",
        LogoCommandCategory::Graphics);
    add("ST", "ST", "Show the turtle cursor.",
        LogoCommandCategory::Graphics);
    add("HIDETURTLE", "HIDETURTLE", "Hide the turtle cursor.",
        LogoCommandCategory::Graphics);
    add("HT", "HT", "Hide the turtle cursor.",
        LogoCommandCategory::Graphics);
    add("SETPENCOLOR", "SETPENCOLOR color", "Set the pen color.",
        LogoCommandCategory::Graphics);
    add("SETPC", "SETPC color", "Set the pen color.",
        LogoCommandCategory::Graphics);
    add("SETSCREENCOLOR", "SETSCREENCOLOR color", "Set the canvas color.",
        LogoCommandCategory::Graphics);
    add("SETBACKGROUND", "SETBACKGROUND color", "Set the canvas color.",
        LogoCommandCategory::Graphics);
    add("SETFLOODCOLOR", "SETFLOODCOLOR color", "Set the fill color.",
        LogoCommandCategory::Graphics);
    add("PENSIZE", "PENSIZE width", "Set the pen width.",
        LogoCommandCategory::Graphics);
    add("SETPENSIZE", "SETPENSIZE width", "Set the pen width.",
        LogoCommandCategory::Graphics);
    add("PENNORMAL", "PENNORMAL", "Restore the normal pen mode.",
        LogoCommandCategory::Graphics);
    add("PENERASE", "PENERASE", "Use the pen in erase mode.",
        LogoCommandCategory::Graphics);
    add("PENREVERSE", "PENREVERSE", "Use the pen in reverse mode.",
        LogoCommandCategory::Graphics);
    add("WRAP", "WRAP", "Wrap turtle movement at canvas edges.",
        LogoCommandCategory::Graphics);
    add("FENCE", "FENCE", "Constrain the turtle to the canvas.",
        LogoCommandCategory::Graphics);
    add("WINDOW", "WINDOW", "Allow the turtle beyond canvas edges.",
        LogoCommandCategory::Graphics);
    add("CLEAN", "CLEAN", "Clear the drawing without resetting the turtle.",
        LogoCommandCategory::Graphics);
    add("CLEARSCREEN", "CLEARSCREEN", "Clear the canvas and reset the turtle.",
        LogoCommandCategory::Graphics);
    add("CS", "CS", "Clear the canvas and reset the turtle.",
        LogoCommandCategory::Graphics);
    add("POLYSTART", "POLYSTART", "Begin collecting a filled polygon.",
        LogoCommandCategory::Graphics);
    add("POLYEND", "POLYEND", "Close the current polygon.",
        LogoCommandCategory::Graphics);
    add("FILL", "FILL", "Fill the collected polygon.",
        LogoCommandCategory::Graphics);
    add("ELLIPSEARC", "ELLIPSEARC radius start end",
        "Draw an elliptical arc.", LogoCommandCategory::Graphics);
    add("LABEL", "LABEL text", "Draw text at the turtle position.",
        LogoCommandCategory::Graphics);
    add("LABELSIZE", "LABELSIZE points", "Set the label font size.",
        LogoCommandCategory::Graphics);
    add("SETLABELSIZE", "SETLABELSIZE points", "Set the label font size.",
        LogoCommandCategory::Graphics);
    add("SETLABELFONT", "SETLABELFONT name", "Set the label font.",
        LogoCommandCategory::Graphics);
    add("SETPIXEL", "SETPIXEL color", "Set a pixel at the turtle's position.",
        LogoCommandCategory::Graphics);
    add("PIXEL", "PIXEL", "Report the color at the turtle's position.",
        LogoCommandCategory::Reporter);

    add("TO", "TO name :parameter ...", "Define a reusable procedure.",
        LogoCommandCategory::Language);
    add("END", "END", "End a procedure definition.",
        LogoCommandCategory::Language);
    add("REPEAT", "REPEAT count [commands]", "Repeat a block of commands.",
        LogoCommandCategory::Language);
    add("IF", "IF condition [commands]", "Run a block when its condition is true.",
        LogoCommandCategory::Language);
    add("IFELSE", "IFELSE condition [yes] [no]",
        "Choose between two command blocks.", LogoCommandCategory::Language);
    add("WHILE", "WHILE condition [commands]",
        "Repeat a block while a condition is true.",
        LogoCommandCategory::Language);
    add("UNTIL", "UNTIL condition [commands]",
        "Repeat a block until a condition is true.",
        LogoCommandCategory::Language);
    add("FOREVER", "FOREVER [commands]", "Repeat a block continuously.",
        LogoCommandCategory::Language);
    add("MAKE", "MAKE \"name value", "Create or update a variable.",
        LogoCommandCategory::Language);
    add("LOCAL", "LOCAL \"name", "Create a local variable.",
        LogoCommandCategory::Language);
    add("LOCALMAKE", "LOCALMAKE \"name value",
        "Create or update a local variable.", LogoCommandCategory::Language);
    add("OUTPUT", "OUTPUT value", "Return a value from a procedure.",
        LogoCommandCategory::Language);
    add("OP", "OP value", "Return a value from a procedure.",
        LogoCommandCategory::Language);
    add("STOP", "STOP", "Stop the current procedure or script.",
        LogoCommandCategory::Language);
    add("REPCOUNT", "REPCOUNT", "Report the current repeat iteration.",
        LogoCommandCategory::Reporter);
    add("PI", "PI", "Report the value of pi.", LogoCommandCategory::Reporter);
    add("TRUE", "TRUE", "Report the boolean value true.",
        LogoCommandCategory::Reporter);
    add("FALSE", "FALSE", "Report the boolean value false.",
        LogoCommandCategory::Reporter);
    add("THING", "THING \"name", "Report a variable's value.",
        LogoCommandCategory::Reporter);
    add("SUM", "SUM number number", "Add two numbers.",
        LogoCommandCategory::Reporter);
    add("DIFFERENCE", "DIFFERENCE number number", "Subtract two numbers.",
        LogoCommandCategory::Reporter);
    add("PRODUCT", "PRODUCT number number", "Multiply two numbers.",
        LogoCommandCategory::Reporter);
    add("QUOTIENT", "QUOTIENT number number", "Divide two numbers.",
        LogoCommandCategory::Reporter);
    add("REMAINDER", "REMAINDER number number", "Report a remainder.",
        LogoCommandCategory::Reporter);
    add("MODULO", "MODULO number number", "Report a modulo result.",
        LogoCommandCategory::Reporter);
    add("POWER", "POWER number number", "Raise a number to a power.",
        LogoCommandCategory::Reporter);
    add("ABS", "ABS number", "Report the absolute value.",
        LogoCommandCategory::Reporter);
    add("INT", "INT number", "Report the integer part.",
        LogoCommandCategory::Reporter);
    add("ROUND", "ROUND number", "Round to the nearest integer.",
        LogoCommandCategory::Reporter);
    add("SQRT", "SQRT number", "Report a square root.",
        LogoCommandCategory::Reporter);
    add("SIN", "SIN degrees", "Report a sine value.",
        LogoCommandCategory::Reporter);
    add("COS", "COS degrees", "Report a cosine value.",
        LogoCommandCategory::Reporter);
    add("TAN", "TAN degrees", "Report a tangent value.",
        LogoCommandCategory::Reporter);
    add("EXP", "EXP number", "Report e raised to a power.",
        LogoCommandCategory::Reporter);
    add("LN", "LN number", "Report the natural logarithm.",
        LogoCommandCategory::Reporter);
    add("LOG10", "LOG10 number", "Report the base-10 logarithm.",
        LogoCommandCategory::Reporter);
    add("MIN", "MIN number number", "Report the smaller number.",
        LogoCommandCategory::Reporter);
    add("MAX", "MAX number number", "Report the larger number.",
        LogoCommandCategory::Reporter);
    add("AND", "AND boolean boolean", "Report whether both values are true.",
        LogoCommandCategory::Reporter);
    add("OR", "OR boolean boolean", "Report whether either value is true.",
        LogoCommandCategory::Reporter);
    add("NOT", "NOT boolean", "Invert a boolean value.",
        LogoCommandCategory::Reporter);
    add("EQUAL?", "EQUAL? value value", "Compare two values.",
        LogoCommandCategory::Reporter);
    add("NOTEQUAL?", "NOTEQUAL? value value", "Compare two values.",
        LogoCommandCategory::Reporter);
    add("LESS?", "LESS? number number", "Compare two numbers.",
        LogoCommandCategory::Reporter);
    add("GREATER?", "GREATER? number number", "Compare two numbers.",
        LogoCommandCategory::Reporter);
    add("WORD", "WORD value value", "Join two words.",
        LogoCommandCategory::Reporter);
    add("LIST", "LIST value value", "Create a two-item list.",
        LogoCommandCategory::Reporter);
    add("SENTENCE", "SENTENCE list list", "Join two lists.",
        LogoCommandCategory::Reporter);
    add("SE", "SE list list", "Join two lists.",
        LogoCommandCategory::Reporter);
    add("FIRST", "FIRST list", "Report the first item.",
        LogoCommandCategory::Reporter);
    add("LAST", "LAST list", "Report the last item.",
        LogoCommandCategory::Reporter);
    add("ITEM", "ITEM index list", "Report an item by its one-based index.",
        LogoCommandCategory::Reporter);
    add("COUNT", "COUNT value", "Report the number of items.",
        LogoCommandCategory::Reporter);
    add("EMPTY?", "EMPTY? value", "Report whether a word or list is empty.",
        LogoCommandCategory::Reporter);
    add("MEMBER?", "MEMBER? value list", "Test whether a list contains a value.",
        LogoCommandCategory::Reporter);
    add("FPUT", "FPUT value list", "Add a value to the front of a list.",
        LogoCommandCategory::Reporter);
    add("LPUT", "LPUT value list", "Add a value to the end of a list.",
        LogoCommandCategory::Reporter);
    add("BUTFIRST", "BUTFIRST list", "Report a list without its first item.",
        LogoCommandCategory::Reporter);
    add("BUTLAST", "BUTLAST list", "Report a list without its last item.",
        LogoCommandCategory::Reporter);
    add("PICK", "PICK list", "Choose a random item from a list.",
        LogoCommandCategory::Reporter);
    add("REVERSE", "REVERSE list", "Reverse a list or word.",
        LogoCommandCategory::Reporter);
    add("WORD?", "WORD? value", "Test whether a value is a word.",
        LogoCommandCategory::Reporter);
    add("LIST?", "LIST? value", "Test whether a value is a list.",
        LogoCommandCategory::Reporter);
    add("NUMBER?", "NUMBER? value", "Test whether a value is numeric.",
        LogoCommandCategory::Reporter);
    add("BOOLEAN?", "BOOLEAN? value", "Test whether a value is boolean.",
        LogoCommandCategory::Reporter);
    add("RANDOM", "RANDOM limit", "Choose an integer from zero to limit minus one.",
        LogoCommandCategory::Reporter);
    add("ARCSIN", "ARCSIN number", "Report an inverse sine in degrees.",
        LogoCommandCategory::Reporter);
    add("ARCCOS", "ARCCOS number", "Report an inverse cosine in degrees.",
        LogoCommandCategory::Reporter);
    add("ARCTAN", "ARCTAN number", "Report an inverse tangent in degrees.",
        LogoCommandCategory::Reporter);
    add("RADARCSIN", "RADARCSIN number", "Report an inverse sine in radians.",
        LogoCommandCategory::Reporter);
    add("RADARCCOS", "RADARCCOS number", "Report an inverse cosine in radians.",
        LogoCommandCategory::Reporter);
    add("RADARCTAN", "RADARCTAN number", "Report an inverse tangent in radians.",
        LogoCommandCategory::Reporter);
    return result;
  }();
  return commands;
}

std::vector<LogoCommandInfo> find_logo_commands(std::string_view prefix,
                                                std::string_view script,
                                                std::size_t maximum_results) {
  const auto normalized = uppercase(prefix);
  std::vector<LogoCommandInfo> matches;
  std::unordered_set<std::string> seen;
  const auto append = [&](const LogoCommandInfo& command) {
    if (matches.size() >= maximum_results ||
        command.name.rfind(normalized, 0) != 0 ||
        !seen.insert(command.name).second) {
      return;
    }
    matches.push_back(command);
  };

  for (const auto& command : logo_command_catalog()) {
    append(command);
  }
  if (matches.size() < maximum_results) {
    for (const auto& procedure : procedures_from_script(script)) {
      append(procedure);
    }
  }
  return matches;
}

std::optional<LogoCommandHint> logo_command_hint_at(
    std::u32string_view script, std::size_t caret) {
  caret = std::min(caret, script.size());
  const auto line_start =
      script.substr(0, caret).find_last_of(U"\r\n");
  auto start = line_start == std::u32string_view::npos ? 0 : line_start + 1;
  while (start < caret && is_space(script[start])) {
    ++start;
  }
  if (start < caret && script[start] == U'[') {
    ++start;
    while (start < caret && is_space(script[start])) {
      ++start;
    }
  }
  if (start >= caret || script[start] == U';' || script[start] == U'"' ||
      script[start] == U':') {
    return std::nullopt;
  }

  auto command_end = start;
  while (command_end < caret && is_word_character(script[command_end])) {
    ++command_end;
  }
  if (command_end == start) {
    return std::nullopt;
  }
  const auto command_name = uppercase_ascii(script.substr(start, command_end - start));
  auto command = find_builtin(command_name);
  if (command == nullptr) {
    std::string utf8_line;
    for (const auto character : script) {
      if (character > 0x7f) {
        utf8_line.push_back('?');
      } else {
        utf8_line.push_back(static_cast<char>(character));
      }
    }
    const auto procedure =
        find_procedure(utf8_line, command_name);
    if (!procedure) {
      return std::nullopt;
    }
    static thread_local LogoCommandInfo procedure_storage;
    procedure_storage = *procedure;
    command = &procedure_storage;
  }

  std::vector<std::string> parameters;
  {
    std::istringstream signature(command->signature);
    std::string token;
    signature >> token;
    while (signature >> token) {
      parameters.push_back(std::move(token));
    }
  }

  std::size_t completed_parameters = 0;
  bool current_token = false;
  bool in_string = false;
  std::size_t bracket_depth = 0;
  for (auto position = command_end; position < caret; ++position) {
    const auto character = script[position];
    if (character == U';' && !in_string) {
      return std::nullopt;
    }
    if (character == U'"') {
      if (!current_token) {
        current_token = true;
      }
      in_string = !in_string;
      continue;
    }
    if (!in_string && (character == U'[' || character == U'(')) {
      if (!current_token) {
        current_token = true;
      }
      ++bracket_depth;
      continue;
    }
    if (!in_string && (character == U']' || character == U')')) {
      if (bracket_depth > 0) {
        --bracket_depth;
      }
      continue;
    }
    if (!in_string && bracket_depth == 0 && is_space(character)) {
      if (current_token) {
        ++completed_parameters;
        current_token = false;
      }
      continue;
    }
    current_token = true;
  }

  std::string parameter = "Arguments complete";
  if (completed_parameters < parameters.size()) {
    parameter = "Next: " + parameters[completed_parameters];
  }
  return LogoCommandHint{command->signature, std::move(parameter),
                         command->description};
}

}  // namespace LogoMidi
