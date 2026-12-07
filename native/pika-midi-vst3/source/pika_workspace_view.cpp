#include "pika_workspace_view.hpp"

#include "pika_controller.hpp"
#include "pika_music_runtime.hpp"
#include "pika_version.h"

#include "vstgui/lib/cfileselector.h"
#include "vstgui/lib/controls/cbuttons.h"
#include "vstgui/lib/controls/ctextlabel.h"
#include "vstgui/lib/ctexteditor.h"
#include "vstgui/lib/vstguibase.h"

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

  status_label_ = new VSTGUI::CMultiLineTextLabel(
      {button_left, 132.0, width - 12.0, height - 10.0});
  status_label_->setBackColor({10, 16, 27, 255});
  status_label_->setFontColor({132, 150, 177, 255});
  status_label_->setFont(VSTGUI::kNormalFontSmall);
  status_label_->setText("Edit the Python script, then press Run.");
  addView(status_label_);
}

void PikaWorkspaceView::onTextEditorCreated(
    const VSTGUI::ITextEditor& editor) {
  text_editor_ = &editor;
  editor.setPlainText(kStarterProgram, true);
}

void PikaWorkspaceView::onTextEditorDestroyed(
    const VSTGUI::ITextEditor& editor) {
  if (text_editor_ == &editor) {
    text_editor_ = nullptr;
  }
}

void PikaWorkspaceView::onTextEditorTextChanged(
    const VSTGUI::ITextEditor&) {}

void PikaWorkspaceView::valueChanged(VSTGUI::CControl* control) {
  if (control == nullptr) {
    return;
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
  const auto result = compileMusicScript(script);
  if (!result.succeeded) {
    set_status(result.error);
    return;
  }
  if (controller_->sendMidiPlan(result.plan) != Steinberg::kResultOk) {
    set_status("Could not send the MIDI plan to the host.");
    return;
  }
  set_status("Loaded " + std::to_string(result.plan.events.size()) +
             " MIDI events. Start transport to play the loop.");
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
