#pragma once

#include "pika_editor_assistance.hpp"

#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/cviewcontainer.h"
#include "vstgui/lib/controls/icontrollistener.h"

#include <vector>

namespace VSTGUI {
class CControl;
class CMultiLineTextLabel;
class CTextButton;
struct ITextEditor;
}  // namespace VSTGUI

namespace PyShiftDelay {

using PikaMidi::PikaSyntaxKind;
using PikaMidi::PikaSyntaxSpan;

class Controller;

class Editor final : public VSTGUI::CViewContainer,
                     public VSTGUI::IControlListener,
                     public VSTGUI::TextEditorControllerAdapter,
                     public VSTGUI::TextEditorColorization::IStyleProvider {
 public:
  Editor(const VSTGUI::CRect& size, Controller* controller);
  ~Editor() noexcept override = default;

  void valueChanged(VSTGUI::CControl* control) override;
  void onTextEditorCreated(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorDestroyed(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorTextChanged(const VSTGUI::ITextEditor& editor) override;
  void beginDraw(
      const VSTGUI::TextEditorColorization::IEditorExt& editor) override;
  VSTGUI::TextEditorColorization::IStyleProvider::Styles getStyles(
      const VSTGUI::TextEditorColorization::IEditorExt& editor,
      std::size_t begin_offset, std::size_t length) override;
  void endDraw(
      const VSTGUI::TextEditorColorization::IEditorExt&) override {}

 private:
  void setStatus(const std::string& text);
  void loadExample();

  Controller* controller_ = nullptr;
  const VSTGUI::ITextEditor* text_editor_ = nullptr;
  VSTGUI::CMultiLineTextLabel* status_label_ = nullptr;
  std::vector<PikaSyntaxSpan> syntax_spans_;
};

}  // namespace PyShiftDelay
