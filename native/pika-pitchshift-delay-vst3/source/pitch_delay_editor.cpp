#include "pitch_delay_editor.hpp"

#include "pitch_delay_controller.hpp"

#include "vstgui/plugin-bindings/vst3editor.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <string_view>

namespace PyShiftDelay {
namespace {

constexpr std::int32_t kRunButtonTag = 801;
constexpr std::int32_t kExampleButtonTag = 802;
constexpr const char* kStarterScript =
    "import music\n"
    "\n"
    "# Notes become taps when their MIDI note-off occurs.\n"
    "# MIDI 60 is unshifted; velocity sets the tap level.\n"
    "music.velocity(96)\n"
    "music.gate(0.8)\n"
    "music.swing(58)\n"
    "\n"
    "# Fractional ratchets create five note events, hence five taps.\n"
    "music.ratchet(4.1)\n"
    "music.note(60, 1.0)\n"
    "music.rest(0.25)\n"
    "music.note(67, 0.5)\n"
    "music.chord([60, 64, 67], 0.5)\n";

VSTGUI::CColor syntaxColor(PikaSyntaxKind kind) {
  using Kind = PikaSyntaxKind;
  switch (kind) {
    case Kind::Keyword:
      return {205, 156, 255, 255};
    case Kind::Builtin:
      return {255, 201, 130, 255};
    case Kind::MathModule:
    case Kind::MathFunction:
      return {116, 208, 232, 255};
    case Kind::MusicModule:
    case Kind::MusicFunction:
      return {112, 216, 176, 255};
    case Kind::Number:
      return {246, 190, 82, 255};
    case Kind::String:
      return {180, 220, 145, 255};
    case Kind::Comment:
      return {132, 150, 177, 255};
    case Kind::Operator:
      return {212, 220, 232, 255};
    case Kind::BracketLevelOne:
      return {246, 190, 82, 255};
    case Kind::BracketLevelTwo:
      return {116, 208, 232, 255};
    case Kind::BracketLevelThree:
      return {205, 156, 255, 255};
    case Kind::UnmatchedBracket:
      return {255, 96, 96, 255};
    case Kind::PlainText:
      break;
  }
  return {230, 237, 248, 255};
}

bool isIdentifierCharacter(char32_t value) {
  return (value >= U'a' && value <= U'z') ||
         (value >= U'A' && value <= U'Z') ||
         (value >= U'0' && value <= U'9') || value == U'_';
}

template <std::size_t CommandCount>
void addModuleSyntax(
    std::u32string_view text, std::u32string_view module,
    const std::array<std::u32string_view, CommandCount>& commands,
    std::vector<PikaSyntaxSpan>& spans) {
  for (std::size_t index = 0; index + module.size() <= text.size(); ++index) {
    if (text.substr(index, module.size()) != module ||
        (index > 0 && isIdentifierCharacter(text[index - 1])) ||
        (index + module.size() < text.size() &&
         isIdentifierCharacter(text[index + module.size()]))) {
      continue;
    }
    spans.push_back({index, module.size(), PikaSyntaxKind::MusicModule});
    const auto dot = index + module.size();
    if (dot >= text.size() || text[dot] != U'.') {
      continue;
    }
    const auto function_start = dot + 1;
    for (const auto command : commands) {
      if (text.substr(function_start, command.size()) == command &&
          (function_start + command.size() == text.size() ||
           !isIdentifierCharacter(text[function_start + command.size()]))) {
        spans.push_back(
            {function_start, command.size(), PikaSyntaxKind::MusicFunction});
        break;
      }
    }
  }
  std::stable_sort(spans.begin(), spans.end(),
                   [](const PikaSyntaxSpan& left,
                      const PikaSyntaxSpan& right) {
                     return left.start < right.start;
                   });
}

void addDelaySyntax(std::u32string_view text,
                    std::vector<PikaSyntaxSpan>& spans) {
  constexpr std::array<std::u32string_view, 5> kCommands{
      U"tap_ms", U"tap_beats", U"swing", U"ratchet", U"ratchet_spacing"};
  addModuleSyntax(text, U"delay", kCommands, spans);
}

void addMusicSyntax(std::u32string_view text,
                    std::vector<PikaSyntaxSpan>& spans) {
  constexpr std::array<std::u32string_view, 12> kCommands{
      U"velocity", U"gate", U"note", U"chord", U"rest", U"wait",
      U"steal", U"extend", U"anticipate", U"ratchet",
      U"ratchet_spacing", U"swing"};
  addModuleSyntax(text, U"music", kCommands, spans);
}

}  // namespace

Editor::Editor(const VSTGUI::CRect& size, Controller* controller)
    : CViewContainer(size), controller_(controller) {
  setBackgroundColor({16, 24, 39, 255});
  setTransparency(false);

  const double width = size.getWidth();
  const double height = size.getHeight();
  const double button_left = width - 172.0;
  auto* text_editor = VSTGUI::createNewTextEditor(
      {12.0, 10.0, button_left - 12.0, height - 10.0}, this);
  if (text_editor != nullptr) {
    addView(text_editor);
  }

  auto* run = new VSTGUI::CTextButton(
      {button_left, 10.0, width - 12.0, 46.0}, this, kRunButtonTag, "Prepare");
  run->setTextColor({246, 190, 82, 255});
  run->setFrameColor({49, 68, 94, 255});
  run->setRoundRadius(5.0);
  addView(run);

  auto* example = new VSTGUI::CTextButton(
      {button_left, 56.0, width - 12.0, 92.0}, this, kExampleButtonTag,
      "Load example");
  example->setTextColor({230, 237, 248, 255});
  example->setFrameColor({49, 68, 94, 255});
  example->setRoundRadius(5.0);
  addView(example);

  auto* help = new VSTGUI::CMultiLineTextLabel(
      {button_left, 106.0, width - 12.0, 226.0});
  help->setBackColor({16, 24, 39, 255});
  help->setFontColor({173, 190, 214, 255});
  help->setFont(VSTGUI::kNormalFontSmall);
  help->setText(
      "Prepare compiles Python; native DSP runs during playback.\n\n"
      "Music mode: music.note/chord/rest\n"
      "Note ends set beat timing; pitch is relative to MIDI 60.\n"
      "music.swing, music.ratchet, music.ratchet_spacing\n\n"
      "Direct delay.tap_* calls remain available. See offline help.");
  addView(help);

  status_label_ = new VSTGUI::CMultiLineTextLabel(
      {button_left, 244.0, width - 12.0, height - 10.0});
  status_label_->setBackColor({10, 16, 27, 255});
  status_label_->setFontColor({116, 208, 232, 255});
  status_label_->setFont(VSTGUI::kNormalFontSmall);
  status_label_->setText("Ready. Press Prepare, then play audio.");
  addView(status_label_);
}

void Editor::onTextEditorCreated(const VSTGUI::ITextEditor& editor) {
  text_editor_ = &editor;
  VSTGUI::ITextEditor::Style style;
  style.backColor = {10, 16, 27, 255};
  style.textColor = {230, 237, 248, 255};
  style.cursorColor = {246, 190, 82, 255};
  style.selectionBackColor = {27, 39, 57, 255};
  style.frameColor = {49, 68, 94, 255};
  style.lineNumberTextColor = {132, 150, 177, 200};
  style.lineNumberTextSelectedColor = {246, 190, 82, 255};
  style.tabWidth = 4;
  editor.setStyle(style);
  editor.setPlainText(kStarterScript, true);
}

void Editor::onTextEditorDestroyed(const VSTGUI::ITextEditor& editor) {
  if (text_editor_ == &editor) {
    text_editor_ = nullptr;
    syntax_spans_.clear();
  }
}

void Editor::onTextEditorTextChanged(const VSTGUI::ITextEditor&) {}

void Editor::beginDraw(
    const VSTGUI::TextEditorColorization::IEditorExt& editor) {
  syntax_spans_.clear();
  editor.readText(0, editor.getTextLength(), [this](std::u32string_view text) {
    syntax_spans_ = PikaMidi::highlight_python_script(text);
    addDelaySyntax(text, syntax_spans_);
    addMusicSyntax(text, syntax_spans_);
  });
}

VSTGUI::TextEditorColorization::IStyleProvider::Styles Editor::getStyles(
    const VSTGUI::TextEditorColorization::IEditorExt&,
    std::size_t begin_offset, std::size_t length) {
  VSTGUI::TextEditorColorization::IStyleProvider::Styles styles;
  const auto end_offset = begin_offset + length;
  for (const auto& span : syntax_spans_) {
    const auto span_end = span.start + span.length;
    if (span_end <= begin_offset) {
      continue;
    }
    if (span.start >= end_offset) {
      break;
    }
    const auto start = std::max(span.start, begin_offset);
    const auto end = std::min(span_end, end_offset);
    if (end > start) {
      styles.push_back(
          {start, end - start, syntaxColor(span.kind)});
    }
  }
  return styles;
}

void Editor::valueChanged(VSTGUI::CControl* control) {
  if (control == nullptr || controller_ == nullptr) {
    return;
  }
  switch (control->getTag()) {
    case kRunButtonTag: {
      if (text_editor_ == nullptr) {
        setStatus("The Python editor is unavailable.");
        return;
      }
      std::string status;
      controller_->compileAndSend(text_editor_->getPlainText(), status);
      setStatus(status);
      break;
    }
    case kExampleButtonTag:
      loadExample();
      break;
    default:
      break;
  }
}

void Editor::setStatus(const std::string& text) {
  if (status_label_ != nullptr) {
    status_label_->setText(text.c_str());
  }
}

void Editor::loadExample() {
  if (text_editor_ != nullptr) {
    text_editor_->setPlainText(kStarterScript, true);
    setStatus("Example loaded. Press Prepare to validate and apply it.");
  }
}

}  // namespace PyShiftDelay
