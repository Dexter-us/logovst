#include "logo_workspace_view.hpp"

#include "controller.hpp"
#include "graphics_canvas_view.hpp"
#include "logo_midi/music_script.hpp"
#include "logo_midi/turtle_interpreter.hpp"
#include "logo_command_catalog.hpp"
#include "version.h"

#include "vstgui/lib/ccolor.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/cfileselector.h"
#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/vstguibase.h"

#include <algorithm>
#include <cctype>
#include <exception>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace LogoMidi {
namespace {

constexpr int32_t kRunButtonTag = 1;
constexpr int32_t kLoadButtonTag = 2;
constexpr int32_t kSaveButtonTag = 3;
constexpr int32_t kCommandSearchTag = 4;
constexpr int32_t kCommandResultTagBase = 10;
constexpr int32_t kCommandInsertTag = 14;
constexpr std::size_t kMaximumScriptBytes = 64 * 1024;
constexpr double kCanvasWidth = 500.0;
constexpr double kCanvasHeight = 300.0;
constexpr char kStarterProgram[] =
    "; Edit this script, then press Run\n"
    "TO SQUARE :SIZE\n"
    "  IFELSE :SIZE > 60 [ SETPC [46 190 210] ] "
    "[ SETPC [246 190 82] ]\n"
    "  REPEAT 4 [ FD :SIZE RT 90 ]\n"
    "END\n"
    "CS\n"
    "PENSIZE 3\n"
    "SQUARE 90\n"
    "LABEL \"Hello Logo\"";

VSTGUI::CColor syntax_color(LogoSyntaxKind kind) {
  switch (kind) {
    case LogoSyntaxKind::PlainText:
      return {230, 237, 248, 255};
    case LogoSyntaxKind::ControlWord:
      return {207, 165, 255, 255};
    case LogoSyntaxKind::MusicCommand:
      return {102, 204, 255, 255};
    case LogoSyntaxKind::GraphicsCommand:
      return {115, 224, 183, 255};
    case LogoSyntaxKind::Reporter:
      return {185, 205, 255, 255};
    case LogoSyntaxKind::ProcedureName:
    case LogoSyntaxKind::Variable:
      return {246, 190, 82, 255};
    case LogoSyntaxKind::QuotedText:
      return {244, 171, 125, 255};
    case LogoSyntaxKind::Number:
      return {162, 211, 255, 255};
    case LogoSyntaxKind::Comment:
      return {132, 150, 177, 255};
    case LogoSyntaxKind::BracketLevelOne:
      return {246, 190, 82, 255};
    case LogoSyntaxKind::BracketLevelTwo:
      return {106, 205, 255, 255};
    case LogoSyntaxKind::BracketLevelThree:
      return {201, 160, 255, 255};
    case LogoSyntaxKind::UnmatchedBracket:
      return {255, 105, 105, 255};
  }
  return {230, 237, 248, 255};
}

void logo_midi_module_anchor() {}

std::optional<std::filesystem::path> plugin_module_path() {
#if defined(_WIN32)
  HMODULE module = nullptr;
  const auto module_address =
      reinterpret_cast<LPCWSTR>(&logo_midi_module_anchor);
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                              GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          module_address, &module)) {
    return std::nullopt;
  }

  std::wstring buffer(32768, L'\0');
  const auto length = GetModuleFileNameW(
      module, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) {
    return std::nullopt;
  }
  buffer.resize(length);
  return std::filesystem::path(std::move(buffer));
#else
  return std::nullopt;
#endif
}

std::optional<std::filesystem::path> bundled_scripts_directory() {
  const auto module_path = plugin_module_path();
  if (!module_path) {
    return std::nullopt;
  }

  auto candidate = module_path->parent_path();
  for (int depth = 0; depth < 8 && !candidate.empty(); ++depth) {
    std::error_code filesystem_error;
    const bool has_cli =
        std::filesystem::is_regular_file(candidate / "logo-midi.exe",
                                         filesystem_error);
    filesystem_error.clear();
    const bool has_examples =
        std::filesystem::is_directory(candidate / "examples",
                                      filesystem_error);
    if (has_cli && has_examples) {
      const auto scripts = candidate / "Scripts";
      filesystem_error.clear();
      if (!std::filesystem::is_directory(scripts, filesystem_error)) {
        filesystem_error.clear();
        std::filesystem::create_directories(scripts, filesystem_error);
      }
      filesystem_error.clear();
      if (std::filesystem::is_directory(scripts, filesystem_error)) {
        return scripts;
      }
    }

    const auto parent = candidate.parent_path();
    if (parent == candidate) {
      break;
    }
    candidate = parent;
  }
  return std::nullopt;
}

std::filesystem::path initial_script_directory() {
  if (const auto bundled = bundled_scripts_directory()) {
    return *bundled;
  }

  std::error_code filesystem_error;
  const auto working_directory =
      std::filesystem::current_path(filesystem_error);
  if (filesystem_error) {
    return {};
  }

  for (const auto& relative_directory :
       {std::filesystem::path("Scripts"), std::filesystem::path("examples"),
        std::filesystem::path("native") / "examples"}) {
    const auto directory = working_directory / relative_directory;
    filesystem_error.clear();
    if (std::filesystem::is_directory(directory, filesystem_error)) {
      return directory;
    }
  }
  return {};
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

bool completion_word_character(char32_t character) {
  return (character >= U'a' && character <= U'z') ||
         (character >= U'A' && character <= U'Z') ||
         (character >= U'0' && character <= U'9') || character == U'_' ||
         character == U'?' || character == U'!' || character == U'-';
}

}  // namespace

LogoWorkspaceView::LogoWorkspaceView(const VSTGUI::CRect& size,
                                     Controller* controller)
    : CViewContainer(size), controller_(controller) {
  setBackgroundColor({16, 24, 39, 255});
  setTransparency(false);
  graphics_.set_viewport(kCanvasWidth, kCanvasHeight);
  graphics_.set_background_color({16, 24, 39});

  const double width = size.getWidth();
  const double height = size.getHeight();
  const double run_left = width - 224.0;
  canvas_view_ = new GraphicsCanvasView(
      {12.0, 158.0, run_left - 12.0, height - 12.0}, graphics_.canvas(),
      graphics_.state(), graphics_.viewport_width(),
      graphics_.viewport_height());
  addView(canvas_view_);

  auto* editor_view = VSTGUI::createNewTextEditor(
      {12.0, 10.0, run_left - 12.0, 146.0}, this);
  if (editor_view != nullptr) {
    addView(editor_view);
  }

  run_button_ = new VSTGUI::CTextButton(
      {run_left, 8.0, width - 12.0, 38.0}, this, kRunButtonTag, "Run");
  run_button_->setTextColor({246, 190, 82, 255});
  run_button_->setFrameColor({49, 68, 94, 255});
  run_button_->setRoundRadius(5.0);
  addView(run_button_);

  load_button_ = new VSTGUI::CTextButton(
      {run_left, 41.0, width - 12.0, 71.0}, this, kLoadButtonTag, "Load");
  load_button_->setTextColor({230, 237, 248, 255});
  load_button_->setFrameColor({49, 68, 94, 255});
  load_button_->setRoundRadius(5.0);
  addView(load_button_);

  save_button_ = new VSTGUI::CTextButton(
      {run_left, 74.0, width - 12.0, 104.0}, this, kSaveButtonTag, "Save");
  save_button_->setTextColor({230, 237, 248, 255});
  save_button_->setFrameColor({49, 68, 94, 255});
  save_button_->setRoundRadius(5.0);
  addView(save_button_);

  version_label_ = new VSTGUI::CMultiLineTextLabel(
      {run_left, 107.0, width - 12.0, 125.0});
  version_label_->setBackColor({16, 24, 39, 255});
  version_label_->setFontColor({132, 150, 177, 255});
  version_label_->setFont(VSTGUI::kNormalFontSmall);
  version_label_->setText("Version " FULL_VERSION_STR);
  addView(version_label_);

  command_search_edit_ = new VSTGUI::CTextEdit(
      {run_left, 128.0, width - 12.0, 151.0}, this, kCommandSearchTag, "");
  command_search_edit_->setBackColor({10, 16, 27, 255});
  command_search_edit_->setFontColor({230, 237, 248, 255});
  command_search_edit_->setFrameColor({49, 68, 94, 255});
  command_search_edit_->setFont(VSTGUI::kNormalFontSmall);
  command_search_edit_->setPlaceholderString(
      VSTGUI::UTF8String("Search command names"));
  command_search_edit_->setImmediateTextChange(true);
  addView(command_search_edit_);

  for (std::size_t index = 0; index < 4; ++index) {
    const double top = 155.0 + static_cast<double>(index) * 23.0;
    command_result_buttons_[index] = new VSTGUI::CTextButton(
        {run_left, top, width - 12.0, top + 21.0}, this,
        kCommandResultTagBase + static_cast<int32_t>(index), "");
    command_result_buttons_[index]->setTextColor({230, 237, 248, 255});
    command_result_buttons_[index]->setFrameColor({49, 68, 94, 255});
    command_result_buttons_[index]->setFont(VSTGUI::kNormalFontSmall);
    command_result_buttons_[index]->setRoundRadius(3.0);
    command_result_buttons_[index]->setVisible(false);
    addView(command_result_buttons_[index]);
  }

  command_details_label_ = new VSTGUI::CMultiLineTextLabel(
      {run_left, 250.0, width - 12.0, 296.0});
  command_details_label_->setBackColor({16, 24, 39, 255});
  command_details_label_->setFontColor({132, 150, 177, 255});
  command_details_label_->setFont(VSTGUI::kNormalFontSmall);
  command_details_label_->setText("Search or type a command for help.");
  addView(command_details_label_);

  command_insert_button_ = new VSTGUI::CTextButton(
      {run_left, 298.0, width - 12.0, 320.0}, this,
      kCommandInsertTag, "Insert selected command");
  command_insert_button_->setTextColor({246, 190, 82, 255});
  command_insert_button_->setFrameColor({49, 68, 94, 255});
  command_insert_button_->setFont(VSTGUI::kNormalFontSmall);
  command_insert_button_->setRoundRadius(3.0);
  addView(command_insert_button_);

  parameter_hint_label_ = new VSTGUI::CMultiLineTextLabel(
      {run_left, 323.0, width - 12.0, 360.0});
  parameter_hint_label_->setBackColor({16, 24, 39, 255});
  parameter_hint_label_->setFontColor({102, 204, 255, 255});
  parameter_hint_label_->setFont(VSTGUI::kNormalFontSmall);
  parameter_hint_label_->setText("Parameter hints appear as you type.");
  addView(parameter_hint_label_);

  status_label_ = new VSTGUI::CMultiLineTextLabel(
      {run_left, 363.0, width - 12.0, height - 12.0});
  status_label_->setBackColor({16, 24, 39, 255});
  status_label_->setFontColor({230, 237, 248, 255});
  status_label_->setFont(VSTGUI::kNormalFontSmall);
  status_label_->setText("Edit the sample, then press Run.");
  addView(status_label_);

  if (text_editor_ != nullptr) {
    update_editor_assistance(*text_editor_);
  }
}

LogoWorkspaceView::~LogoWorkspaceView() noexcept {
  if (text_editor_ != nullptr) {
    text_editor_->resetController();
  }
}

void LogoWorkspaceView::onTextEditorCreated(
    const VSTGUI::ITextEditor& editor) {
  text_editor_ = &editor;
  VSTGUI::ITextEditor::Style style;
  style.backColor = {16, 24, 39, 255};
  style.textColor = {230, 237, 248, 255};
  style.cursorColor = {246, 190, 82, 255};
  style.selectionBackColor = {27, 39, 57, 255};
  style.frameColor = {49, 68, 94, 255};
  style.lineNumberTextColor = {132, 150, 177, 200};
  style.lineNumberTextSelectedColor = {246, 190, 82, 255};
  // VSTGUI carries each line's leading whitespace on Return; a two-space Tab
  // width keeps that built-in indentation consistent with the Logo samples.
  style.tabWidth = 2;
  editor.setStyle(style);
  editor.setPlainText(kStarterProgram, true);
}

void LogoWorkspaceView::onTextEditorDestroyed(
    const VSTGUI::ITextEditor& editor) {
  if (text_editor_ == &editor) {
    text_editor_ = nullptr;
    syntax_spans_.clear();
  }
}

void LogoWorkspaceView::onTextEditorTextChanged(
    const VSTGUI::ITextEditor& editor) {
  update_editor_assistance(editor);
}

void LogoWorkspaceView::beginDraw(
    const VSTGUI::TextEditorColorization::IEditorExt& editor) {
  syntax_spans_.clear();
  const auto length = editor.getTextLength();
  editor.readText(0, length, [this](std::u32string_view text) {
    syntax_spans_ = highlight_logo_script(text);
  });
}

VSTGUI::TextEditorColorization::IStyleProvider::Styles
LogoWorkspaceView::getStyles(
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
      styles.push_back({start, end - start, syntax_color(span.kind)});
    }
  }
  return styles;
}

void LogoWorkspaceView::update_editor_assistance(
    const VSTGUI::ITextEditor& editor) {
  const auto* editor_extension =
      dynamic_cast<const VSTGUI::TextEditorColorization::IEditorExt*>(&editor);
  if (editor_extension == nullptr) {
    completion_active_ = false;
    completion_prefix_.clear();
    update_command_results();
    return;
  }

  const auto selection = editor_extension->getSelectionRange();
  completion_start_ = selection.start;
  completion_length_ = selection.end - selection.start;
  completion_active_ = false;
  completion_prefix_.clear();

  editor_extension->readText(
      0, editor_extension->getTextLength(),
      [this, &editor, selection](std::u32string_view text) {
        const auto caret = std::min(selection.end, text.size());
        bool in_comment = false;
        bool in_quoted_text = false;
        auto line_start = text.substr(0, caret).find_last_of(U"\r\n");
        auto position = line_start == std::u32string_view::npos
                            ? 0
                            : line_start + 1;
        for (; position < caret; ++position) {
          if (text[position] == U'"' && !in_comment) {
            in_quoted_text = !in_quoted_text;
          } else if (text[position] == U';' && !in_quoted_text) {
            in_comment = true;
            break;
          }
        }

        if (selection.start == selection.end && !in_comment &&
            !in_quoted_text) {
          auto word_start = caret;
          while (word_start > 0 &&
                 completion_word_character(text[word_start - 1])) {
            --word_start;
          }
          const bool is_variable =
              word_start > 0 && text[word_start - 1] == U':';
          const bool is_quoted_word =
              word_start > 0 && text[word_start - 1] == U'"';
          const auto prefix =
              text.substr(word_start, caret - word_start);
          if (!is_variable && !is_quoted_word && prefix.size() >= 2) {
            completion_prefix_ = uppercase_ascii(prefix);
            completion_active_ = !completion_prefix_.empty();
            if (completion_active_) {
              completion_start_ = word_start;
              completion_length_ = caret - word_start;
            }
          }
        }

        const auto hint =
            logo_command_hint_at(text, selection.start);
        if (hint && parameter_hint_label_ != nullptr) {
          parameter_hint_label_->setText(hint->signature + "\n" +
                                         hint->parameter);
        } else if (parameter_hint_label_ != nullptr) {
          parameter_hint_label_->setText(
              "Type a command or search the reference.");
        }
      });

  update_command_results();
}

void LogoWorkspaceView::update_command_results() {
  const auto script = text_editor_ == nullptr
                          ? std::string{}
                          : text_editor_->getPlainText();
  const auto query = completion_active_
                         ? std::string_view(completion_prefix_)
                         : (command_search_edit_ == nullptr
                                ? std::string_view{}
                                : std::string_view(
                                      command_search_edit_->getText().getString()));
  command_results_ = find_logo_commands(query, script, 4);

  for (std::size_t index = 0; index < 4; ++index) {
    auto* button = command_result_buttons_[index];
    if (button == nullptr) {
      continue;
    }
    const bool visible = index < command_results_.size();
    button->setVisible(visible);
    if (visible) {
      button->setTitle(
          VSTGUI::UTF8String(command_results_[index].signature));
    }
  }

  if (!command_results_.empty()) {
    const auto selected_is_visible = std::any_of(
        command_results_.begin(), command_results_.end(),
        [this](const LogoCommandInfo& command) {
          return command.name == selected_command_.name;
        });
    if (!selected_is_visible) {
      selected_command_ = command_results_.front();
    }
  } else {
    selected_command_ = {};
  }
  update_command_details();
}

void LogoWorkspaceView::update_command_details() {
  if (command_details_label_ == nullptr) {
    return;
  }
  if (selected_command_.name.empty()) {
    command_details_label_->setText("No matching commands.");
    return;
  }
  command_details_label_->setText(selected_command_.signature + "\n" +
                                  selected_command_.description);
}

void LogoWorkspaceView::choose_command_result(std::size_t index) {
  if (index >= command_results_.size()) {
    return;
  }
  selected_command_ = command_results_[index];
  if (completion_active_) {
    insert_command(selected_command_, completion_start_, completion_length_);
  } else {
    update_command_details();
  }
}

void LogoWorkspaceView::insert_command(const LogoCommandInfo& command,
                                       std::size_t start,
                                       std::size_t length) {
  if (text_editor_ == nullptr) {
    return;
  }
  const auto* editor_extension =
      dynamic_cast<const VSTGUI::TextEditorColorization::IEditorExt*>(
          text_editor_);
  if (editor_extension == nullptr) {
    return;
  }

  const auto insertion = command.name + " ";
  if (!editor_extension->replaceRange(start, length, insertion)) {
    status_label_->setText("Could not insert the selected command.");
    return;
  }
  text_editor_->handleCommand(VSTGUI::ITextEditor::Command::TakeFocus);
}

void LogoWorkspaceView::valueChanged(VSTGUI::CControl* control) {
  if (control == command_search_edit_) {
    completion_active_ = false;
    completion_prefix_.clear();
    update_command_results();
    return;
  }

  // CTextButton's default kick style reports both activation and reset.
  // Handle only the activation so Load does not open two modal dialogs.
  if (control == nullptr || control->getValue() != control->getMax()) {
    return;
  }

  if (control == run_button_) {
    run_program();
  } else if (control == load_button_) {
    select_script_file(false);
  } else if (control == save_button_) {
    select_script_file(true);
  } else if (control == command_insert_button_) {
    if (!selected_command_.name.empty()) {
      if (text_editor_ != nullptr) {
        const auto* editor_extension =
            dynamic_cast<const VSTGUI::TextEditorColorization::IEditorExt*>(
                text_editor_);
        if (editor_extension != nullptr) {
          const auto selection = editor_extension->getSelectionRange();
          insert_command(selected_command_, selection.start,
                         selection.end - selection.start);
        }
      }
    }
  } else {
    for (std::size_t index = 0; index < 4; ++index) {
      if (control == command_result_buttons_[index]) {
        choose_command_result(index);
        return;
      }
    }
  }
}

void LogoWorkspaceView::select_script_file(bool saving) {
  if (status_label_ == nullptr) {
    return;
  }

  const auto style = saving ? VSTGUI::CNewFileSelector::kSelectSaveFile
                            : VSTGUI::CNewFileSelector::kSelectFile;
  auto selector =
      VSTGUI::owned(VSTGUI::CNewFileSelector::create(getFrame(), style));
  if (!selector) {
    status_label_->setText("File dialogs are unavailable.");
    return;
  }

  const VSTGUI::CFileExtension script_extension(
      "Logo scripts", "lgo", "text/plain");
  selector->addFileExtension(script_extension);
  selector->setDefaultExtension(script_extension);
  selector->setTitle(saving ? "Save Logo script" : "Load Logo script");
  if (saving) {
    selector->setDefaultSaveName("script.lgo");
  }

  if (script_directory_.empty()) {
    script_directory_ = initial_script_directory();
  }
  if (!script_directory_.empty()) {
    selector->setInitialDirectory(
        VSTGUI::UTF8String(script_directory_.u8string()));
  }

  selector->runModal();
  if (selector->getNumSelectedFiles() == 0) {
    return;
  }

  const auto* selected_file = selector->getSelectedFile(0);
  if (selected_file == nullptr) {
    return;
  }

  try {
    const auto file_path = std::filesystem::u8path(selected_file);
    script_directory_ = file_path.parent_path();
    if (saving) {
      if (text_editor_ == nullptr) {
        throw std::runtime_error("The script editor is unavailable.");
      }
      const auto script = text_editor_->getPlainText();
      if (script.size() > kMaximumScriptBytes) {
        throw std::runtime_error("Script exceeds the 64 KiB size limit.");
      }
      std::ofstream output(file_path, std::ios::binary | std::ios::trunc);
      if (!output) {
        throw std::runtime_error("Could not write the selected script file.");
      }
      output.write(script.data(), static_cast<std::streamsize>(script.size()));
      output.flush();
      if (!output) {
        throw std::runtime_error("Failed while saving the script file.");
      }
      output.close();
      if (output.fail()) {
        throw std::runtime_error("Failed while saving the script file.");
      }
      status_label_->setText("Script saved.");
    } else {
      if (text_editor_ == nullptr) {
        throw std::runtime_error("The script editor is unavailable.");
      }
      std::ifstream input(file_path, std::ios::binary);
      if (!input) {
        throw std::runtime_error("Could not open the selected script file.");
      }
      std::string script(kMaximumScriptBytes + 1, '\0');
      input.read(script.data(), static_cast<std::streamsize>(script.size()));
      const auto bytes_read = static_cast<std::size_t>(input.gcount());
      if (bytes_read > kMaximumScriptBytes) {
        throw std::runtime_error("Script exceeds the 64 KiB size limit.");
      }
      if (input.bad()) {
        throw std::runtime_error("Could not read the selected script file.");
      }
      script.resize(bytes_read);
      if (!text_editor_->setPlainText(script, true)) {
        throw std::runtime_error("Could not display the selected script.");
      }
      status_label_->setText("Script loaded.");
    }
  } catch (const std::exception& error) {
    status_label_->setText(error.what());
  }
}

void LogoWorkspaceView::run_program() {
  if (text_editor_ == nullptr || status_label_ == nullptr) {
    return;
  }

  const auto script = text_editor_->getPlainText();
  auto next_graphics = graphics_;
  try {
    const auto result = logo_midi::execute_turtle_script(
        script, next_graphics);
    graphics_ = std::move(next_graphics);
    if (controller_ != nullptr) {
      controller_->clearMusicScript();
    }
    update_canvas();
    std::string status =
        "Ran " + std::to_string(result.commands_executed) + " command(s).";
    if (!result.output.empty()) {
      status += "\n" + result.output;
    }
    status_label_->setText(status.c_str());
    return;
  } catch (const std::exception&) {
    // Music scripts share the editor and Run button but do not affect canvas state.
  }

  try {
    const auto music = logo_midi::compile_music_script(script);
    if (controller_ == nullptr) {
      throw std::runtime_error("The VST MIDI output is unavailable.");
    }
    if (controller_->sendMusicScript(script) != Steinberg::kResultOk) {
      throw std::runtime_error("Could not send the music script to the DAW.");
    }
    status_label_->setText("Script loaded. Start transport to output MIDI.");
  } catch (const std::exception& error) {
    status_label_->setText(error.what());
  }
}

void LogoWorkspaceView::update_canvas() {
  if (canvas_view_ == nullptr) {
    return;
  }
  canvas_view_->set_scene(graphics_.canvas(), graphics_.state(),
                          graphics_.viewport_width(),
                          graphics_.viewport_height());
}

}  // namespace LogoMidi
