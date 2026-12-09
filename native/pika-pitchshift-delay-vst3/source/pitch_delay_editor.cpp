#include "pitch_delay_editor.hpp"

#include "pitch_delay_controller.hpp"

#include "vstgui/plugin-bindings/vst3editor.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

namespace PyShiftDelay {
namespace {

constexpr std::int32_t kRunButtonTag = 801;
constexpr std::int32_t kExampleButtonTag = 802;
constexpr const char* kStarterScript =
    "import math\n"
    "import delay\n"
    "\n"
    "# Independent keeps the beat spacing. Select Tape to couple pitch and time.\n"
    "for step in range(4):\n"
    "    pitch = math.sin(step * math.pi / 2) * 12\n"
    "    delay.tap_beats(0.5 * (step + 1), pitch, 0.22, 0.65)\n";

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

void addDelaySyntax(std::u32string_view text,
                    std::vector<PikaSyntaxSpan>& spans) {
  for (std::size_t index = 0; index + 5 <= text.size(); ++index) {
    if (text.substr(index, 5) != U"delay" ||
        (index > 0 && isIdentifierCharacter(text[index - 1])) ||
        (index + 5 < text.size() &&
         isIdentifierCharacter(text[index + 5]))) {
      continue;
    }
    spans.push_back({index, 5, PikaSyntaxKind::MusicModule});
    if (index + 6 >= text.size() || text[index + 5] != U'.') {
      continue;
    }
    const auto function_start = index + 6;
    if (text.substr(function_start, 6) == U"tap_ms" &&
        (function_start + 6 == text.size() ||
         !isIdentifierCharacter(text[function_start + 6]))) {
      spans.push_back(
          {function_start, 6, PikaSyntaxKind::MusicFunction});
    } else if (text.substr(function_start, 9) == U"tap_beats" &&
               (function_start + 9 == text.size() ||
                !isIdentifierCharacter(text[function_start + 9]))) {
      spans.push_back(
          {function_start, 9, PikaSyntaxKind::MusicFunction});
    }
  }
  std::stable_sort(spans.begin(), spans.end(),
                   [](const PikaSyntaxSpan& left,
                      const PikaSyntaxSpan& right) {
                     return left.start < right.start;
                   });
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
      "Python runs when you press Prepare, not in the audio callback.\n\n"
      "delay.tap_ms(time, semitones, feedback, level)\n"
      "delay.tap_beats(time, semitones, feedback, level)\n\n"
      "Each script supports up to 16 taps. Pitch range: +/-12 semitones. "
      "Feedback: 0-0.95.");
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
