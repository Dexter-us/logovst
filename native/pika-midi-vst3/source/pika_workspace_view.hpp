#pragma once

#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/cviewcontainer.h"
#include "vstgui/lib/controls/icontrollistener.h"

#include <filesystem>
#include <string>

namespace VSTGUI {
class CControl;
class CMultiLineTextLabel;
class CTextButton;
class CView;
struct ITextEditor;
}  // namespace VSTGUI

namespace PikaMidi {

class Controller;

class PikaWorkspaceView final : public VSTGUI::CViewContainer,
                                public VSTGUI::IControlListener,
                                public VSTGUI::TextEditorControllerAdapter {
 public:
  PikaWorkspaceView(const VSTGUI::CRect& size, Controller* controller);
  ~PikaWorkspaceView() noexcept override = default;

  void valueChanged(VSTGUI::CControl* control) override;
  void onTextEditorCreated(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorDestroyed(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorTextChanged(const VSTGUI::ITextEditor& editor) override;

 private:
  void run_script();
  void select_script_file(bool saving);
  void set_status(const std::string& text);

  std::filesystem::path script_directory_;
  Controller* controller_ = nullptr;
  const VSTGUI::ITextEditor* text_editor_ = nullptr;
  VSTGUI::CMultiLineTextLabel* status_label_ = nullptr;
};

}  // namespace PikaMidi
