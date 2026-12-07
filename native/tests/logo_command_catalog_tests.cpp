#include "logo_command_catalog.hpp"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

namespace {

void require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

void test_builtin_completion() {
  const auto matches = LogoMidi::find_logo_commands("no", "", 10);
  require(!matches.empty(), "a case-insensitive prefix should find commands");
  require(matches.front().name == "NOTE",
          "music commands should be available in completion");
  bool found_reporter = false;
  for (const auto& match : matches) {
    found_reporter = found_reporter || match.name == "NOT";
  }
  require(found_reporter, "Logo reporters should be available in completion");
}

void test_user_procedure_completion() {
  constexpr std::string_view script =
      "; a user procedure\n"
      "TO ARPEGGIO :ROOT :COUNT\n"
      "  NOTE :ROOT 0.25\n"
      "END\n";
  const auto matches = LogoMidi::find_logo_commands("arp", script, 10);
  require(matches.size() == 1,
          "user procedure completion should filter by its name");
  require(matches.front().signature == "ARPEGGIO :ROOT :COUNT",
          "user procedure completion should include its parameters");
  require(matches.front().category == LogoMidi::LogoCommandCategory::Procedure,
          "user procedures should be identified in the reference panel");
}

void test_parameter_hints() {
  constexpr std::u32string_view note = U"NOTE 60 ";
  const auto note_hint = LogoMidi::logo_command_hint_at(note, note.size());
  require(note_hint.has_value(), "NOTE should have a parameter hint");
  require(note_hint->signature == "NOTE pitch beats",
          "hints should display the full command signature");
  require(note_hint->parameter == "Next: beats",
          "hints should advance to the next argument after whitespace");

  constexpr std::u32string_view chord = U"CHORD [60 64] ";
  const auto chord_hint = LogoMidi::logo_command_hint_at(chord, chord.size());
  require(chord_hint.has_value() && chord_hint->parameter == "Next: beats",
          "a bracketed pitch list should count as one argument");

  constexpr std::u32string_view comment = U"NOTE 60 ; no hint in comments";
  require(!LogoMidi::logo_command_hint_at(comment, comment.size()).has_value(),
          "parameter hints should be hidden inside comments");

  constexpr std::u32string_view procedure =
      U"TO ARP :ROOT :COUNT\nEND\nARP 60 ";
  const auto procedure_hint =
      LogoMidi::logo_command_hint_at(procedure, procedure.size());
  require(procedure_hint.has_value() &&
              procedure_hint->signature == "ARP :ROOT :COUNT" &&
              procedure_hint->parameter == "Next: :COUNT",
          "user-defined procedures should provide parameter hints");
}

}  // namespace

int main() {
  test_builtin_completion();
  test_user_procedure_completion();
  test_parameter_hints();
  std::cout << "All command catalog tests passed.\n";
  return EXIT_SUCCESS;
}
