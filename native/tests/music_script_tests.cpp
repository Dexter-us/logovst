#include "logo_midi/music_script.hpp"

#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void require(bool condition, const char* message) {
  if (!condition) {
    throw std::runtime_error(message);
  }
}

void compiles_music_commands_and_waits() {
  const auto engine = logo_midi::compile_music_script(
      "TEMPO 120\n"
      "CHANNEL 2\n"
      "VELOCITY 88\n"
      "GATE 0.75\n"
      "PROGRAM 10\n"
      "CC 1 20\n"
      "NOTE 60 1\n"
      "CHORD [64 67] 0.5\n"
      "REST 0.5\n"
      "WAIT 30\n");
  require(engine.events().size() == 8, "expected notes and controller events");
  require(engine.beat_position() == 3.0,
          "WAIT at 120 BPM should add one beat after the note, chord and rest");
  require(engine.channel() == 1, "Logo channels are one-based");
  require(engine.tempo_changes().size() == 1 &&
              engine.tempo_changes().front().beats_per_minute == 120.0,
          "the active script tempo should be recorded");
}

void compiles_pitchbend_values_and_rejects_out_of_range_values() {
  const auto engine = logo_midi::compile_music_script(
      "CHANNEL 3\n"
      "PITCHBEND 8192\n"
      "PITCHBEND 0\n"
      "PITCHBEND 16383\n"
      "REST 0.25\n");
  require(engine.events().size() == 3,
          "PITCHBEND should emit one MIDI event per command");
  require(engine.events()[0].status == 0xe2 &&
              engine.events()[0].data1 == 0 &&
              engine.events()[0].data2 == 64,
          "8192 should emit the centered pitch-bend value on channel 3");
  require(engine.events()[1].data1 == 0 && engine.events()[1].data2 == 0,
          "zero should emit maximum downward pitch bend");
  require(engine.events()[2].data1 == 127 && engine.events()[2].data2 == 127,
          "16383 should emit maximum upward pitch bend");

  try {
    (void)logo_midi::compile_music_script("PITCHBEND 16384\nNOTE 60 1\n");
  } catch (const std::runtime_error& error) {
    const std::string message = error.what();
    require(message.find("Line 1:") == 0 &&
                message.find("between 0 and 16383") != std::string::npos,
            "out-of-range pitch bend should report its source line and range");
    return;
  }
  throw std::runtime_error("out-of-range pitch bend should fail");
}

void compiles_slides_with_pitchwheel_ramps_and_rejects_ratchets() {
  const auto engine = logo_midi::compile_music_script(
      "GATE 1\n"
      "SLIDE 60 67 1\n");
  require(engine.events().size() == 52,
          "SLIDE should emit one held note and a timed pitch-wheel ramp");
  require(engine.events().front().status == 0xe0 &&
              engine.events().front().data1 == 0 &&
              engine.events().front().data2 == 64,
          "SLIDE should begin with the pitch wheel centered");
  require(engine.events()[1].status == 0x90 &&
              engine.events()[1].data1 == 60,
          "SLIDE should start a note at the requested source pitch");
  require(engine.events()[engine.events().size() - 2].status == 0x80 &&
              engine.events()[engine.events().size() - 2].data1 == 60,
          "SLIDE should release its held source note at the requested duration");
  require(engine.events().back().status == 0xe0 &&
              engine.events().back().data1 == 0 &&
              engine.events().back().data2 == 64,
          "SLIDE should reset the pitch wheel after the note");
  require(engine.beat_position() == 1.0,
          "SLIDE should advance the timeline by its requested duration");

  for (const auto* script : {"SLIDE 60 128 1\n", "SLIDE 60 67 0\n",
                             "RATCHET 2\nSLIDE 60 67 1\n"}) {
    try {
      (void)logo_midi::compile_music_script(script);
    } catch (const std::runtime_error&) {
      continue;
    }
    throw std::runtime_error("invalid or ratcheted SLIDE should fail");
  }
}

void rejects_invalid_commands_with_line_number() {
  try {
    (void)logo_midi::compile_music_script("NOTE 60 1\nBAD 2\n");
  } catch (const std::runtime_error& error) {
    require(std::string(error.what()).find("Line 2:") == 0,
            "parser error should identify the source line");
    return;
  }
  throw std::runtime_error("unsupported command should fail");
}

void records_tempo_changes_for_realtime_playback() {
  const auto engine = logo_midi::compile_music_script(
      "TEMPO 120\nNOTE 60 1\nTEMPO 60\nWAIT 60\nNOTE 62 1\n");
  require(engine.tempo_changes().size() == 2,
          "tempo changes should be retained in the compiled script");
  require(engine.tempo_changes()[1].beat == 1.0 &&
              engine.tempo_changes()[1].beats_per_minute == 60.0,
          "tempo change should keep its script position and value");
  require(engine.beat_position() == 3.0,
          "WAIT should convert to beats using the tempo active at that point");
}

void compiles_steal_and_anticipate_commands() {
  const auto engine = logo_midi::compile_music_script(
      "GATE 0.8\n"
      "NOTE 60 1\n"
      "STEAL 0.25\n"
      "ANTICIPATE 0.1\n"
      "NOTE 62 1\n");
  require(engine.events().size() == 4, "expected two notes");
  require(std::abs(engine.events()[1].beat - 0.9) < 1e-9,
          "ANTICIPATE should move the next note and its release earlier");
  require(std::abs(engine.events()[2].beat - 1.05) < 1e-9,
          "STEAL should lengthen the previous note's release");
  require(std::abs(engine.events()[3].beat - 1.7) < 1e-9,
          "the anticipated note duration should start from its earlier onset");
}

void extend_advances_the_cursor_after_lengthening_the_previous_note() {
  const auto engine = logo_midi::compile_music_script(
      "GATE 1\n"
      "NOTE 60 1\n"
      "EXTEND 0.25\n"
      "NOTE 64 1\n");
  require(engine.events().size() == 4, "EXTEND should preserve both notes");
  require(std::abs(engine.events()[1].beat - 1.25) < 1e-9,
          "EXTEND should lengthen the previous note by the requested beats");
  require(std::abs(engine.events()[2].beat - 1.25) < 1e-9,
          "the next note should begin after the extended timeline position");
  require(std::abs(engine.beat_position() - 2.25) < 1e-9,
          "EXTEND should advance the timeline cursor");

  const auto loop_engine = logo_midi::compile_music_script(
      "GATE 1\n"
      "REPEAT 2 [ NOTE 60 0.5 EXTEND 0.25 ]\n");
  require(std::abs(loop_engine.beat_position() - 1.5) < 1e-9,
          "EXTEND should work inside a repeated music block");
}

void swings_eighth_note_pairs_and_can_return_to_straight_timing() {
  const auto engine = logo_midi::compile_music_script(
      "SWING 58\n"
      "NOTE 60 0.5\n"
      "NOTE 62 0.5\n"
      "SWING 50\n"
      "NOTE 64 0.5\n"
      "NOTE 65 0.5\n");
  std::vector<double> note_onsets;
  for (const auto& event : engine.events()) {
    if ((event.status & 0xf0) == 0x90 && event.data2 > 0) {
      note_onsets.push_back(event.beat);
    }
  }
  const std::vector<double> expected{0.0, 0.58, 1.0, 1.5};
  require(note_onsets.size() == expected.size() &&
              engine.beat_position() == 2.0,
          "swing must preserve phrase length and emit all notes");
  for (std::size_t index = 0; index < expected.size(); ++index) {
    require(std::abs(note_onsets[index] - expected[index]) < 1e-9,
            "SWING 58 should delay the offbeat to 58 percent");
  }

  for (const auto* script : {"SWING 49\nNOTE 60 1\n",
                             "SWING 76\nNOTE 60 1\n"}) {
    try {
      (void)logo_midi::compile_music_script(script);
    } catch (const std::runtime_error& error) {
      const std::string message = error.what();
      require(message.find("Line 1:") == 0 &&
                  message.find("between 50 and 75 percent") !=
                      std::string::npos,
              "invalid swing should report its valid range and source line");
      continue;
    }
    throw std::runtime_error("out-of-range swing should fail");
  }
}

void maps_scale_degrees_for_major_and_minor_keys() {
  const auto engine = logo_midi::compile_music_script(
      "KEY C MAJOR\n"
      "NOTE DEGREE 1 0.25\n"
      "NOTE DEGREE 3 0.25\n"
      "NOTE DEGREE 5 0.25\n"
      "NOTE DEGREE 8 0.25\n"
      "CHORD [DEGREE 1 DEGREE 3 DEGREE 5] 0.25\n"
      "KEY A MINOR\n"
      "NOTE DEGREE 1 0.25\n"
      "NOTE DEGREE 3 0.25\n"
      "NOTE 60 0.25\n"
      "KEY F# MINOR\n"
      "NOTE DEGREE 3 0.25\n");
  std::vector<int> pitches;
  for (const auto& event : engine.events()) {
    if ((event.status & 0xf0) == 0x90 && event.data2 > 0) {
      pitches.push_back(event.data1);
    }
  }
  const std::vector<int> expected{60, 64, 67, 72, 60, 64,
                                  67, 69, 72, 60, 69};
  require(pitches == expected,
          "scale degrees should follow the selected major or minor key");
}

void ratchet_commands_keep_note_duration_and_use_fractional_spacing() {
  const auto full = logo_midi::compile_music_script(
      "GATE 0.8\n"
      "RATCHET 4.1\n"
      "NOTE 60 1\n"
      "NOTE 62 1\n");
  std::vector<double> full_onsets;
  std::vector<double> full_offsets;
  int second_note_onsets = 0;
  for (const auto& event : full.events()) {
    const auto family = event.status & 0xf0;
    if (event.data1 == 60 && family == 0x90 && event.data2 > 0) {
      full_onsets.push_back(event.beat);
    } else if (event.data1 == 60 && family == 0x80) {
      full_offsets.push_back(event.beat);
    } else if (event.data1 == 62 && family == 0x90 && event.data2 > 0) {
      ++second_note_onsets;
      require(std::abs(event.beat - 1.0) < 1e-9,
              "ratchets must not move the next note or shorten the phrase");
    }
  }
  require(full.beat_position() == 2.0 && full_onsets.size() == 5 &&
              full_offsets.size() == 5 && second_note_onsets == 1,
          "RATCHET 4.1 should make five hits without changing note duration");
  for (std::size_t hit = 0; hit < full_onsets.size(); ++hit) {
    require(std::abs(full_onsets[hit] - static_cast<double>(hit) / 4.1) <
                1e-9,
            "RATCHET hit spacing should use the fractional density");
  }
  require(std::abs(full_offsets.back() - 1.0) < 1e-9,
          "the final RATCHET note-off must not pass the note boundary");

  const auto spacing = logo_midi::compile_music_script(
      "GATE 0.8\n"
      "RATCHETSPACING 4.1\n"
      "NOTE 60 1\n");
  std::vector<double> spacing_onsets;
  std::vector<double> spacing_offsets;
  for (const auto& event : spacing.events()) {
    const auto family = event.status & 0xf0;
    if (event.data1 == 60 && family == 0x90 && event.data2 > 0) {
      spacing_onsets.push_back(event.beat);
    } else if (event.data1 == 60 && family == 0x80) {
      spacing_offsets.push_back(event.beat);
    }
  }
  require(spacing.beat_position() == 1.0 && spacing_onsets.size() == 4 &&
              spacing_offsets.size() == 4,
          "RATCHETSPACING 4.1 should keep four whole hits");
  for (std::size_t hit = 0; hit < spacing_onsets.size(); ++hit) {
    require(std::abs(spacing_onsets[hit] - static_cast<double>(hit) / 4.1) <
                1e-9,
            "RATCHETSPACING should use the fractional density");
  }
  require(spacing_offsets.back() < 1.0,
          "RATCHETSPACING should leave its unused note tail silent");

  const auto integer = logo_midi::compile_music_script(
      "RATCHET 4.0\nNOTE 60 1\n");
  int integer_onsets = 0;
  for (const auto& event : integer.events()) {
    if ((event.status & 0xf0) == 0x90 && event.data2 > 0) ++integer_onsets;
  }
  require(integer_onsets == 4, "RATCHET 4.0 should mean exactly four hits");
}

void ratchets_repeat_chords_and_reject_invalid_density() {
  const auto engine = logo_midi::compile_music_script(
      "RATCHET 2\n"
      "CHORD [60 64] 1\n"
      "NOTE 67 1\n");
  int chord_hits = 0;
  int following_note_hits = 0;
  for (const auto& event : engine.events()) {
    if ((event.status & 0xf0) != 0x90 || event.data2 == 0) continue;
    if (event.data1 == 60 || event.data1 == 64) ++chord_hits;
    if (event.data1 == 67) ++following_note_hits;
  }
  require(chord_hits == 4 && following_note_hits == 1,
          "ratchets should repeat chords and reset before the next note");

  for (const auto* script : {"RATCHET 0.5\nNOTE 60 1\n",
                             "RATCHETSPACING 65\nNOTE 60 1\n"}) {
    try {
      (void)logo_midi::compile_music_script(script);
    } catch (const std::runtime_error& error) {
      const std::string message = error.what();
      require(message.find("Line 1:") == 0 &&
                  message.find("between 1 and 64") != std::string::npos,
              "invalid ratchet density should report a clear source line");
      continue;
    }
    throw std::runtime_error("invalid ratchet density should fail");
  }
}

void supports_random_notes_in_numeric_expressions() {
  const auto engine = logo_midi::compile_music_script(
      "NOTE (60 + RANDOM 12) 0.5\n"
      "NOTE random 12 0.5\n"
      "CHORD [60 (60 + RANDOM 12)] 1\n");
  require(engine.events().size() == 8,
          "expected two notes and a two-note chord");
  require(engine.events()[0].data1 >= 60 && engine.events()[0].data1 <= 71,
          "RANDOM pitch expression should stay within its requested range");
  require(engine.events()[2].data1 >= 0 && engine.events()[2].data1 <= 11,
          "standalone RANDOM should return a value below its limit");
  require(engine.events()[5].data1 >= 60 && engine.events()[5].data1 <= 71,
          "RANDOM expressions should work inside chord pitch lists");
}

void supports_numeric_variables_and_logo_reporters() {
  const std::string script =
      "RERANDOM 25\n"
      "MAKE \"BASE 60\n"
      "MAKE \"MID SUM :BASE RANDOM 12\n"
      "MAKE \"POWERED POWER 2 3\n"
      "NOTE :MID 0.5\n"
      "NOTE (SUM :BASE (INT 2.9)) 0.25\n"
      "NOTE (MAX :POWERED (SQRT 144)) 0.5\n"
      "NOTE (LESS? 2 3) 0.5\n"
      "NOTE (THING \"BASE) 0.5\n";
  const auto first = logo_midi::compile_music_script(script);
  const auto repeated = logo_midi::compile_music_script(script);
  require(first.events().size() == 10,
          "expected five variable/reporter-driven notes");
  require(first.events()[0].data1 >= 60 && first.events()[0].data1 <= 71,
          "MAKE should store evaluated RANDOM reporter results");
  require(first.events()[2].data1 == 62,
          "arithmetic and INT should compose inside an expression");
  require(first.events()[4].data1 == 12,
          "MAX and SQRT should evaluate as numeric reporters");
  require(first.events()[6].data1 == 1,
          "comparison reporters should return numeric booleans");
  require(first.events()[8].data1 == 60,
          "THING should read a variable by its quoted name");
  for (std::size_t index = 0; index < first.events().size(); index += 2) {
    require(first.events()[index].data1 == repeated.events()[index].data1,
            "RERANDOM with the same seed should reproduce the same notes");
  }
}

void supports_words_lists_reporter_procedures_and_control_flow() {
  const auto engine = logo_midi::compile_music_script(
      "TO TRANSPOSE :PITCH :AMOUNT\n"
      "OUTPUT SUM :PITCH :AMOUNT\n"
      "END\n"
      "TO SCALE :BASE\n"
      "OUTPUT LIST :BASE SUM :BASE 2\n"
      "END\n"
      "TO NAME4 :PITCH\n"
      "OUTPUT WORD \"C :PITCH\n"
      "END\n"
      "TO PLAY :PITCH\n"
      "NOTE :PITCH 0.25\n"
      "END\n"
      "MAKE \"MOTIF SENTENCE SCALE 60 [64]\n"
      "MAKE \"VOICES SENTENCE :MOTIF [67 71]\n"
      "MAKE \"VOICES LPUT TRANSPOSE LAST :MOTIF 8 :VOICES\n"
      "MAKE \"NAME NAME4 4\n"
      "REPEAT 3 [ NOTE ITEM REPCOUNT :MOTIF 0.25 ]\n"
      "PLAY FIRST :MOTIF\n"
      "MAKE \"INDEX 0\n"
      "WHILE [ :INDEX < 2 ] [\n"
      "  NOTE ITEM SUM :INDEX 1 :MOTIF 0.5\n"
      "  MAKE \"INDEX SUM :INDEX 1\n"
      "]\n"
      "UNTIL [ :INDEX >= 3 ] [\n"
      "  NOTE 67 0.25\n"
      "  MAKE \"INDEX SUM :INDEX 1\n"
      "]\n"
      "IFELSE AND MEMBER? 72 :VOICES EQUAL? FIRST :NAME \"C [\n"
      "  NOTE TRANSPOSE FIRST :MOTIF 12 0.5\n"
      "] [ REST 0.5 ]\n");
  require(engine.events().size() == 16,
          "expected notes from REPEAT, WHILE, procedure calls, and IFELSE");
  const int expected_pitches[] = {60, 62, 64, 60, 60, 62, 67, 72};
  for (std::size_t note = 0; note < 8; ++note) {
    require(engine.events()[note * 2].data1 == expected_pitches[note],
            "Logo values and control flow should produce the expected note sequence");
  }
  require(engine.beat_position() == 2.75,
          "only selected branches and loop iterations should advance time");
}

void bounds_forever_loops_for_offline_rendering() {
  try {
    (void)logo_midi::compile_music_script("NOTE 60 0.25\nFOREVER []\n");
  } catch (const std::runtime_error& error) {
    require(std::string(error.what()).find("4096-iteration safety limit") !=
                std::string::npos,
            "FOREVER should stop with an explicit safety-limit error");
    return;
  }
  throw std::runtime_error("FOREVER should not run without a safety limit");
}

}  // namespace

int main() {
  try {
    compiles_music_commands_and_waits();
    compiles_pitchbend_values_and_rejects_out_of_range_values();
    compiles_slides_with_pitchwheel_ramps_and_rejects_ratchets();
    rejects_invalid_commands_with_line_number();
    records_tempo_changes_for_realtime_playback();
    compiles_steal_and_anticipate_commands();
    extend_advances_the_cursor_after_lengthening_the_previous_note();
    swings_eighth_note_pairs_and_can_return_to_straight_timing();
    maps_scale_degrees_for_major_and_minor_keys();
    ratchet_commands_keep_note_duration_and_use_fractional_spacing();
    ratchets_repeat_chords_and_reject_invalid_density();
    supports_random_notes_in_numeric_expressions();
    supports_numeric_variables_and_logo_reporters();
    supports_words_lists_reporter_procedures_and_control_flow();
    bounds_forever_loops_for_offline_rendering();
  } catch (const std::exception& error) {
    std::cerr << "Music script test failed: " << error.what() << '\n';
    return 1;
  }
  std::cout << "Music script tests passed.\n";
  return 0;
}
