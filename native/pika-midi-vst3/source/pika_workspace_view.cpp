#include "pika_workspace_view.hpp"

#include "pika_controller.hpp"
#include "pika_music_runtime.hpp"
#include "pika_version.h"

#include "vstgui/lib/ccolor.h"
#include "vstgui/lib/cfileselector.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "vstgui/lib/controls/ctextedit.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/vstguibase.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace PikaMidi {
namespace {

constexpr std::int32_t kRunButtonTag = 1;
constexpr std::int32_t kLoadButtonTag = 2;
constexpr std::int32_t kSaveButtonTag = 3;
constexpr std::int32_t kCommandSearchTag = 4;
constexpr std::int32_t kCommandResultTagBase = 10;
constexpr std::int32_t kCommandInsertTag = 14;
constexpr std::size_t kMaximumScriptBytes = 64 * 1024;
constexpr char kStarterProgram[] =
    "import music\n"
    "\n"
    "music.tempo(110)\n"
    "music.channel(1)\n"
    "music.velocity(96)\n"
    "music.gate(0.85)\n"
    "music.swing(58)\n"
    "\n"
    "# C-minor bass loop: it repeats for as long as the host plays.\n"
    "for pitch in [36, 36, 43, 31, 36, 38, 43, 31]:\n"
    "    music.note(pitch, 0.5)\n"
    "    music.rest(0.5)\n";

VSTGUI::CColor syntax_color(PikaSyntaxKind kind) {
  switch (kind) {
    case PikaSyntaxKind::PlainText:
      return {230, 237, 248, 255};
    case PikaSyntaxKind::Keyword:
      return {207, 165, 255, 255};
    case PikaSyntaxKind::Builtin:
      return {185, 205, 255, 255};
    case PikaSyntaxKind::MusicModule:
      return {102, 204, 255, 255};
    case PikaSyntaxKind::MusicFunction:
      return {115, 224, 183, 255};
    case PikaSyntaxKind::MathModule:
      return {162, 211, 255, 255};
    case PikaSyntaxKind::MathFunction:
      return {246, 190, 82, 255};
    case PikaSyntaxKind::Number:
      return {162, 211, 255, 255};
    case PikaSyntaxKind::String:
      return {244, 171, 125, 255};
    case PikaSyntaxKind::Comment:
      return {132, 150, 177, 255};
    case PikaSyntaxKind::Operator:
      return {201, 160, 255, 255};
    case PikaSyntaxKind::BracketLevelOne:
      return {246, 190, 82, 255};
    case PikaSyntaxKind::BracketLevelTwo:
      return {106, 205, 255, 255};
    case PikaSyntaxKind::BracketLevelThree:
      return {201, 160, 255, 255};
    case PikaSyntaxKind::UnmatchedBracket:
      return {255, 105, 105, 255};
  }
  return {230, 237, 248, 255};
}

std::string ascii_string(std::u32string_view value) {
  std::string result;
  result.reserve(value.size());
  for (const auto character : value) {
    if (character > 0x7f) {
      return {};
    }
    result.push_back(static_cast<char>(character));
  }
  return result;
}

bool completion_word_character(char32_t character) {
  return (character >= U'a' && character <= U'z') ||
         (character >= U'A' && character <= U'Z') ||
         (character >= U'0' && character <= U'9') || character == U'_' ||
         character == U'.';
}

bool cursor_is_in_comment_or_string(std::u32string_view text,
                                    std::size_t caret) {
  caret = std::min(caret, text.size());
  auto position = std::size_t{0};
  char32_t quote = U'\0';
  bool triple_quote = false;
  bool escaped = false;
  for (; position < caret; ++position) {
    const auto character = text[position];
    if (quote == U'\0' && character == U'#') {
      while (position < caret && text[position] != U'\n' &&
             text[position] != U'\r') {
        ++position;
      }
      if (position == caret) {
        return true;
      }
      continue;
    }
    if (quote != U'\0') {
      if (triple_quote && character == quote && position + 2 < caret &&
          text[position + 1] == quote && text[position + 2] == quote) {
        quote = U'\0';
        triple_quote = false;
        position += 2;
        continue;
      }
      if (escaped) {
        escaped = false;
      } else if (character == U'\\') {
        escaped = true;
      } else if (!triple_quote && character == quote) {
        quote = U'\0';
      }
      continue;
    }
    if (character == U'\'' || character == U'"') {
      quote = character;
      triple_quote = position + 2 < caret && text[position + 1] == character &&
                     text[position + 2] == character;
      if (triple_quote) {
        position += 2;
      }
    }
  }
  return quote != U'\0';
}

void pika_midi_module_anchor() {}

std::optional<std::filesystem::path> plugin_module_path() {
#if defined(_WIN32)
  HMODULE module = nullptr;
  const auto module_address =
      reinterpret_cast<LPCWSTR>(&pika_midi_module_anchor);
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

std::filesystem::path user_data_directory() {
#if defined(_WIN32)
  std::wstring buffer(32768, L'\0');
  const auto length = GetEnvironmentVariableW(
      L"LOCALAPPDATA", buffer.data(), static_cast<DWORD>(buffer.size()));
  if (length == 0 || length >= buffer.size()) {
    return {};
  }
  buffer.resize(length);
  return std::filesystem::path(std::move(buffer));
#else
  if (const auto* config = std::getenv("XDG_CONFIG_HOME");
      config != nullptr && config[0] != '\0') {
    return std::filesystem::u8path(config);
  }
  if (const auto* home = std::getenv("HOME");
      home != nullptr && home[0] != '\0') {
    return std::filesystem::u8path(home) / ".config";
  }
  return {};
#endif
}

std::filesystem::path script_directory_preference_file() {
  const auto root = user_data_directory();
  if (root.empty()) {
    return {};
  }
  return root / "Dexter U.S." / "PyLogo Groove" / "script-directory.txt";
}

std::optional<std::filesystem::path> read_saved_script_directory() {
  const auto preference_file = script_directory_preference_file();
  if (preference_file.empty()) {
    return std::nullopt;
  }
  std::ifstream input(preference_file, std::ios::binary);
  std::string saved_path;
  if (!input || !std::getline(input, saved_path) || saved_path.empty()) {
    return std::nullopt;
  }
  const auto directory = std::filesystem::u8path(saved_path);
  std::error_code error;
  if (std::filesystem::is_directory(directory, error) && !error) {
    return directory;
  }
  return std::nullopt;
}

bool remember_script_directory(const std::filesystem::path& directory) {
  const auto preference_file = script_directory_preference_file();
  if (preference_file.empty() || directory.empty()) {
    return false;
  }
  std::error_code error;
  std::filesystem::create_directories(preference_file.parent_path(), error);
  if (error) {
    return false;
  }
  std::ofstream output(preference_file, std::ios::binary | std::ios::trunc);
  if (!output) {
    return false;
  }
  const auto saved_path = directory.u8string();
  output.write(saved_path.data(),
               static_cast<std::streamsize>(saved_path.size()));
  output.put('\n');
  output.flush();
  return static_cast<bool>(output);
}

std::filesystem::path initial_script_directory() {
  if (const auto saved_directory = read_saved_script_directory()) {
    return *saved_directory;
  }

  if (const auto module_path = plugin_module_path()) {
    auto candidate = module_path->parent_path();
    for (int depth = 0; depth < 8 && !candidate.empty(); ++depth) {
      std::error_code error;
      const bool has_examples =
          std::filesystem::is_directory(candidate / "examples", error);
      error.clear();
      auto scripts = candidate / "Scripts";
      if (has_examples) {
        if (!std::filesystem::is_directory(scripts, error)) {
          error.clear();
          std::filesystem::create_directories(scripts, error);
        }
        error.clear();
        if (std::filesystem::is_directory(scripts, error) && !error) {
          return scripts;
        }
      }
      const auto parent = candidate.parent_path();
      if (parent == candidate) {
        break;
      }
      candidate = parent;
    }
  }

  const auto user_data = user_data_directory();
  if (!user_data.empty()) {
    const auto user_scripts =
        user_data / "Dexter U.S." / "PyLogo Groove" / "Scripts";
    std::error_code error;
    std::filesystem::create_directories(user_scripts, error);
    if (!error && std::filesystem::is_directory(user_scripts, error) &&
        !error) {
      return user_scripts;
    }
  }

  std::error_code error;
  const auto working_directory = std::filesystem::current_path(error);
  if (error) {
    return {};
  }
  for (const auto& relative :
       {std::filesystem::path("Scripts"),
        std::filesystem::path("native") / "pika-midi-vst3" / "examples",
        std::filesystem::path("examples")}) {
    const auto candidate = working_directory / relative;
    error.clear();
    if (std::filesystem::is_directory(candidate, error)) {
      return candidate;
    }
  }
  return working_directory;
}

}  // namespace

PikaWorkspaceView::PikaWorkspaceView(const VSTGUI::CRect& size,
                                     Controller* controller)
    : CViewContainer(size), controller_(controller) {
  setBackgroundColor({16, 24, 39, 255});
  setTransparency(false);

  const double width = size.getWidth();
  const double height = size.getHeight();
  const double button_left = width - 184.0;
  auto* editor = VSTGUI::createNewTextEditor(
      {12.0, 10.0, button_left - 12.0, height - 12.0}, this);
  if (editor != nullptr) {
    addView(editor);
  }

  auto* run = new VSTGUI::CTextButton(
      {button_left, 10.0, width - 12.0, 42.0}, this, kRunButtonTag, "Run");
  run->setTextColor({246, 190, 82, 255});
  run->setFrameColor({49, 68, 94, 255});
  run->setRoundRadius(5.0);
  addView(run);

  auto* load = new VSTGUI::CTextButton(
      {button_left, 50.0, width - 12.0, 82.0}, this, kLoadButtonTag, "Load");
  load->setTextColor({230, 237, 248, 255});
  load->setFrameColor({49, 68, 94, 255});
  load->setRoundRadius(5.0);
  addView(load);

  auto* save = new VSTGUI::CTextButton(
      {button_left, 90.0, width - 12.0, 122.0}, this, kSaveButtonTag, "Save");
  save->setTextColor({230, 237, 248, 255});
  save->setFrameColor({49, 68, 94, 255});
  save->setRoundRadius(5.0);
  addView(save);

  command_search_edit_ = new VSTGUI::CTextEdit(
      {button_left, 132.0, width - 12.0, 154.0}, this, kCommandSearchTag, "");
  command_search_edit_->setBackColor({10, 16, 27, 255});
  command_search_edit_->setFontColor({230, 237, 248, 255});
  command_search_edit_->setFrameColor({49, 68, 94, 255});
  command_search_edit_->setFont(VSTGUI::kNormalFontSmall);
  command_search_edit_->setPlaceholderString(
      VSTGUI::UTF8String("Search Python/music"));
  command_search_edit_->setImmediateTextChange(true);
  addView(command_search_edit_);

  for (std::size_t index = 0; index < 4; ++index) {
    const double top = 157.0 + static_cast<double>(index) * 23.0;
    command_result_buttons_[index] = new VSTGUI::CTextButton(
        {button_left, top, width - 12.0, top + 21.0}, this,
        kCommandResultTagBase + static_cast<std::int32_t>(index), "");
    command_result_buttons_[index]->setTextColor({230, 237, 248, 255});
    command_result_buttons_[index]->setFrameColor({49, 68, 94, 255});
    command_result_buttons_[index]->setFont(VSTGUI::kNormalFontSmall);
    command_result_buttons_[index]->setRoundRadius(3.0);
    command_result_buttons_[index]->setVisible(false);
    addView(command_result_buttons_[index]);
  }

  command_details_label_ = new VSTGUI::CMultiLineTextLabel(
      {button_left, 253.0, width - 12.0, 299.0});
  command_details_label_->setBackColor({16, 24, 39, 255});
  command_details_label_->setFontColor({132, 150, 177, 255});
  command_details_label_->setFont(VSTGUI::kNormalFontSmall);
  command_details_label_->setText("Search or select a Python/music command.");
  addView(command_details_label_);

  command_insert_button_ = new VSTGUI::CTextButton(
      {button_left, 302.0, width - 12.0, 324.0}, this,
      kCommandInsertTag, "Insert command");
  command_insert_button_->setTextColor({246, 190, 82, 255});
  command_insert_button_->setFrameColor({49, 68, 94, 255});
  command_insert_button_->setFont(VSTGUI::kNormalFontSmall);
  command_insert_button_->setRoundRadius(3.0);
  addView(command_insert_button_);

  parameter_hint_label_ = new VSTGUI::CMultiLineTextLabel(
      {button_left, 328.0, width - 12.0, 352.0});
  parameter_hint_label_->setBackColor({16, 24, 39, 255});
  parameter_hint_label_->setFontColor({102, 204, 255, 255});
  parameter_hint_label_->setFont(VSTGUI::kNormalFontSmall);
  parameter_hint_label_->setText("Type music. or math. for completion.");
  addView(parameter_hint_label_);

  status_label_ = new VSTGUI::CMultiLineTextLabel(
      {button_left, 356.0, width - 12.0, height - 8.0});
  status_label_->setBackColor({16, 24, 39, 255});
  status_label_->setFontColor({230, 237, 248, 255});
  status_label_->setFont(VSTGUI::kNormalFontSmall);
  status_label_->setText("Ready. Press Run.\nStart transport to play.");
  addView(status_label_);

  update_command_results();
}

void PikaWorkspaceView::onTextEditorCreated(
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
  style.tabWidth = 4;
  editor.setStyle(style);
  editor.setPlainText(kStarterProgram, true);
  update_editor_assistance(editor);
}

void PikaWorkspaceView::onTextEditorDestroyed(
    const VSTGUI::ITextEditor& editor) {
  if (text_editor_ == &editor) {
    text_editor_ = nullptr;
    syntax_spans_.clear();
  }
}

void PikaWorkspaceView::onTextEditorTextChanged(
    const VSTGUI::ITextEditor& editor) {
  update_editor_assistance(editor);
}

void PikaWorkspaceView::beginDraw(
    const VSTGUI::TextEditorColorization::IEditorExt& editor) {
  syntax_spans_.clear();
  editor.readText(0, editor.getTextLength(), [this](std::u32string_view text) {
    syntax_spans_ = highlight_python_script(text);
  });
}

VSTGUI::TextEditorColorization::IStyleProvider::Styles
PikaWorkspaceView::getStyles(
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

void PikaWorkspaceView::update_editor_assistance(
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
        if (selection.start == selection.end &&
            !cursor_is_in_comment_or_string(text, caret)) {
          auto word_start = caret;
          while (word_start > 0 &&
                 completion_word_character(text[word_start - 1])) {
            --word_start;
          }
          const auto prefix = ascii_string(text.substr(word_start, caret - word_start));
          if (prefix.size() >= 2) {
            completion_prefix_ = prefix;
            completion_active_ = true;
            completion_start_ = word_start;
            completion_length_ = caret - word_start;
          }
        }

        const auto hint = pika_command_hint_at(text, selection.start);
        if (hint && parameter_hint_label_ != nullptr) {
          parameter_hint_label_->setText(hint->signature + "\n" +
                                         hint->parameter);
        } else if (parameter_hint_label_ != nullptr) {
          parameter_hint_label_->setText(
              "Type music. or math. for completion.");
        }
      });

  update_command_results();
}

void PikaWorkspaceView::update_command_results() {
  std::string_view query;
  std::string search_storage;
  if (completion_active_) {
    query = completion_prefix_;
  } else if (command_search_edit_ != nullptr) {
    search_storage = command_search_edit_->getText().getString();
    query = search_storage;
  }
  command_results_ = find_pika_commands(query, 4);

  for (std::size_t index = 0; index < 4; ++index) {
    auto* button = command_result_buttons_[index];
    if (button == nullptr) {
      continue;
    }
    const bool visible = index < command_results_.size();
    button->setVisible(visible);
    if (visible) {
      button->setTitle(VSTGUI::UTF8String(command_results_[index].name));
    }
  }

  if (!command_results_.empty()) {
    const auto selected_is_visible = std::any_of(
        command_results_.begin(), command_results_.end(),
        [this](const PikaCommandInfo& command) {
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

void PikaWorkspaceView::update_command_details() {
  if (command_details_label_ == nullptr) {
    return;
  }
  if (selected_command_.name.empty()) {
    command_details_label_->setText("No matching Python/music commands.");
    return;
  }
  command_details_label_->setText(selected_command_.signature + "\n" +
                                  selected_command_.description);
}

void PikaWorkspaceView::choose_command_result(std::size_t index) {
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

void PikaWorkspaceView::insert_command(const PikaCommandInfo& command,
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

  completion_active_ = false;
  completion_prefix_.clear();
  if (!editor_extension->replaceRange(start, length, command.name)) {
    set_status("Could not insert the selected command.");
    return;
  }
  text_editor_->handleCommand(VSTGUI::ITextEditor::Command::TakeFocus);
}

void PikaWorkspaceView::valueChanged(VSTGUI::CControl* control) {
  if (control == nullptr) {
    return;
  }
  if (control == command_search_edit_) {
    completion_active_ = false;
    completion_prefix_.clear();
    update_command_results();
    return;
  }
  // CTextButton reports activation and then resets its kick-style value.
  if (control->getValue() != control->getMax()) {
    return;
  }
  if (control == command_insert_button_) {
    if (!selected_command_.name.empty() && text_editor_ != nullptr) {
      const auto* editor_extension =
          dynamic_cast<const VSTGUI::TextEditorColorization::IEditorExt*>(
              text_editor_);
      if (editor_extension != nullptr) {
        const auto selection = editor_extension->getSelectionRange();
        insert_command(selected_command_, selection.start,
                       selection.end - selection.start);
      }
    }
    return;
  }
  for (std::size_t index = 0; index < 4; ++index) {
    if (control == command_result_buttons_[index]) {
      choose_command_result(index);
      return;
    }
  }
  switch (control->getTag()) {
    case kRunButtonTag:
      run_script();
      break;
    case kLoadButtonTag:
      select_script_file(false);
      break;
    case kSaveButtonTag:
      select_script_file(true);
      break;
  }
}

void PikaWorkspaceView::run_script() {
  if (text_editor_ == nullptr || controller_ == nullptr) {
    set_status("The Python editor or MIDI output is unavailable.");
    return;
  }
  const auto script = text_editor_->getPlainText();
  if (prepared_script_ == nullptr || prepared_script_source_ != script) {
    prepared_script_source_ = script;
    prepared_script_ =
        std::make_unique<PreparedMusicScript>(prepared_script_source_);
  }
  if (!prepared_script_->is_valid()) {
    set_status(prepared_script_->error());
    return;
  }
  const auto result = prepared_script_->run();
  if (!result.succeeded) {
    set_status(result.error);
    return;
  }
  if (controller_->sendMidiPlan(result.plan) != Steinberg::kResultOk) {
    set_status("Could not send the MIDI plan to the host.");
    return;
  }
  set_status("Loaded " + std::to_string(result.plan.events.size()) +
             " MIDI events.\nStart transport; route to synth.");
}

void PikaWorkspaceView::select_script_file(bool saving) {
  if (status_label_ == nullptr || text_editor_ == nullptr) {
    return;
  }
  const auto style = saving ? VSTGUI::CNewFileSelector::kSelectSaveFile
                            : VSTGUI::CNewFileSelector::kSelectFile;
  auto selector =
      VSTGUI::owned(VSTGUI::CNewFileSelector::create(getFrame(), style));
  if (!selector) {
    set_status("File dialogs are unavailable.");
    return;
  }
  const VSTGUI::CFileExtension extension(
      "Python scripts", "py", "text/x-python");
  selector->addFileExtension(extension);
  selector->setDefaultExtension(extension);
  selector->setTitle(saving ? "Save PyLogo Groove script"
                            : "Load PyLogo Groove script");
  if (saving) {
    selector->setDefaultSaveName("loop.py");
  }
  if (script_directory_.empty()) {
    script_directory_ = initial_script_directory();
    if (!script_directory_.empty()) {
      remember_script_directory(script_directory_);
    }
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
    const auto path = std::filesystem::u8path(selected_file);
    script_directory_ = path.parent_path();
    const bool folder_remembered =
        remember_script_directory(script_directory_);
    if (saving) {
      const auto script = text_editor_->getPlainText();
      if (script.size() > kMaximumScriptBytes) {
        throw std::runtime_error("Script exceeds the 64 KiB size limit.");
      }
      std::ofstream output(path, std::ios::binary | std::ios::trunc);
      if (!output) {
        throw std::runtime_error("Could not write the selected script.");
      }
      output.write(script.data(), static_cast<std::streamsize>(script.size()));
      output.flush();
      if (!output) {
        throw std::runtime_error("Failed while saving the script.");
      }
      set_status(folder_remembered ? "Script saved. Folder remembered."
                                   : "Script saved, but the folder could not "
                                     "be remembered.");
    } else {
      std::ifstream input(path, std::ios::binary);
      if (!input) {
        throw std::runtime_error("Could not open the selected script.");
      }
      std::string script(kMaximumScriptBytes + 1, '\0');
      input.read(script.data(), static_cast<std::streamsize>(script.size()));
      const auto bytes_read = static_cast<std::size_t>(input.gcount());
      if (bytes_read > kMaximumScriptBytes) {
        throw std::runtime_error("Script exceeds the 64 KiB size limit.");
      }
      if (input.bad()) {
        throw std::runtime_error("Could not read the selected script.");
      }
      script.resize(bytes_read);
      if (!text_editor_->setPlainText(script, true)) {
        throw std::runtime_error("Could not display the selected script.");
      }
      set_status(folder_remembered ? "Script loaded. Folder remembered."
                                   : "Script loaded, but the folder could not "
                                     "be remembered.");
    }
  } catch (const std::exception& error) {
    set_status(error.what());
  }
}

void PikaWorkspaceView::set_status(const std::string& text) {
  if (status_label_ != nullptr) {
    status_label_->setText(text.c_str());
  }
}

}  // namespace PikaMidi
