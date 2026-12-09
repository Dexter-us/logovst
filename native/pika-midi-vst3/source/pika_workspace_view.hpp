#pragma once

#include "pika_editor_assistance.hpp"
#include "pika_music_runtime.hpp"
#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/cviewcontainer.h"
#include "vstgui/lib/controls/icontrollistener.h"

#include <filesystem>
#include <memory>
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

namespace PikaMidi {

class Controller;

class PikaWorkspaceView final : public VSTGUI::CViewContainer,
                                public VSTGUI::IControlListener,
                                public VSTGUI::TextEditorControllerAdapter,
                                public VSTGUI::TextEditorColorization::IStyleProvider {
 public:
  PikaWorkspaceView(const VSTGUI::CRect& size, Controller* controller);
  ~PikaWorkspaceView() noexcept override = default;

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
  void run_script();
  void select_script_file(bool saving);
  void set_status(const std::string& text);
  void update_editor_assistance(const VSTGUI::ITextEditor& editor);
  void update_command_results();
  void update_command_details();
  void choose_command_result(std::size_t index);
  void insert_command(const PikaCommandInfo& command,
                      std::size_t start, std::size_t length);

  std::filesystem::path script_directory_;
  std::string prepared_script_source_;
  std::unique_ptr<PreparedMusicScript> prepared_script_;
  std::vector<PikaSyntaxSpan> syntax_spans_;
  std::vector<PikaCommandInfo> command_results_;
  PikaCommandInfo selected_command_;
  std::string completion_prefix_;
  std::size_t completion_start_ = 0;
  std::size_t completion_length_ = 0;
  Controller* controller_ = nullptr;
  const VSTGUI::ITextEditor* text_editor_ = nullptr;
  VSTGUI::CMultiLineTextLabel* status_label_ = nullptr;
  VSTGUI::CMultiLineTextLabel* command_details_label_ = nullptr;
  VSTGUI::CMultiLineTextLabel* parameter_hint_label_ = nullptr;
  VSTGUI::CTextEdit* command_search_edit_ = nullptr;
  VSTGUI::CTextButton* command_result_buttons_[4] = {};
  VSTGUI::CTextButton* command_insert_button_ = nullptr;
  bool completion_active_ = false;
};

}  // namespace PikaMidi
