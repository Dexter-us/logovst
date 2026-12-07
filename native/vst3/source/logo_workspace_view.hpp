#pragma once

#include "logo_midi/graphics_engine.hpp"
#include "logo_command_catalog.hpp"
#include "logo_syntax_highlighter.hpp"
#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/cviewcontainer.h"
#include "vstgui/lib/controls/icontrollistener.h"

#include <filesystem>
#include <string>
#include <vector>

namespace VSTGUI {
class CControl;
class CMultiLineTextLabel;
class CTextEdit;
class CTextButton;
class CView;
struct ITextEditor;
}  // namespace VSTGUI

namespace LogoMidi {

class GraphicsCanvasView;
class Controller;

class LogoWorkspaceView final : public VSTGUI::CViewContainer,
                                public VSTGUI::IControlListener,
                                public VSTGUI::TextEditorControllerAdapter,
                                public VSTGUI::TextEditorColorization::IStyleProvider {
 public:
  explicit LogoWorkspaceView(const VSTGUI::CRect& size, Controller* controller);
  ~LogoWorkspaceView() noexcept override;

  void valueChanged(VSTGUI::CControl* control) override;
  void onTextEditorCreated(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorDestroyed(const VSTGUI::ITextEditor& editor) override;
  void onTextEditorTextChanged(const VSTGUI::ITextEditor& editor) override;
  void beginDraw(
      const VSTGUI::TextEditorColorization::IEditorExt& editor) override;
  VSTGUI::TextEditorColorization::IStyleProvider::Styles getStyles(
      const VSTGUI::TextEditorColorization::IEditorExt& editor,
      std::size_t beginOffset, std::size_t length) override;
  void endDraw(
      const VSTGUI::TextEditorColorization::IEditorExt&) override {}

 private:
  void run_program();
  void select_script_file(bool saving);
  void update_canvas();
  void update_editor_assistance(const VSTGUI::ITextEditor& editor);
  void update_command_results();
  void update_command_details();
  void choose_command_result(std::size_t index);
  void insert_command(const LogoCommandInfo& command,
                      std::size_t start, std::size_t length);

  logo_midi::TurtleGraphicsEngine graphics_;
  std::vector<LogoSyntaxSpan> syntax_spans_;
  std::vector<LogoCommandInfo> command_results_;
  LogoCommandInfo selected_command_;
  std::filesystem::path script_directory_;
  std::string completion_prefix_;
  std::size_t completion_start_ = 0;
  std::size_t completion_length_ = 0;
  Controller* controller_ = nullptr;
  const VSTGUI::ITextEditor* text_editor_ = nullptr;
  GraphicsCanvasView* canvas_view_ = nullptr;
  VSTGUI::CMultiLineTextLabel* version_label_ = nullptr;
  VSTGUI::CMultiLineTextLabel* command_details_label_ = nullptr;
  VSTGUI::CMultiLineTextLabel* parameter_hint_label_ = nullptr;
  VSTGUI::CMultiLineTextLabel* status_label_ = nullptr;
  VSTGUI::CTextEdit* command_search_edit_ = nullptr;
  VSTGUI::CTextButton* run_button_ = nullptr;
  VSTGUI::CTextButton* load_button_ = nullptr;
  VSTGUI::CTextButton* save_button_ = nullptr;
  VSTGUI::CTextButton* command_result_buttons_[4] = {};
  VSTGUI::CTextButton* command_insert_button_ = nullptr;
  bool completion_active_ = false;
};

}  // namespace LogoMidi
