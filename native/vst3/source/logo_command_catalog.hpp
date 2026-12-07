#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace LogoMidi {

enum class LogoCommandCategory {
  Music,
  Graphics,
  Language,
  Reporter,
  Procedure
};

struct LogoCommandInfo {
  std::string name;
  std::string signature;
  std::string description;
  LogoCommandCategory category = LogoCommandCategory::Language;
};

struct LogoCommandHint {
  std::string signature;
  std::string parameter;
  std::string description;
};

const std::vector<LogoCommandInfo>& logo_command_catalog();
std::vector<LogoCommandInfo> find_logo_commands(
    std::string_view prefix, std::string_view script,
    std::size_t maximum_results = 4);
std::optional<LogoCommandHint> logo_command_hint_at(
    std::u32string_view script, std::size_t caret);

}  // namespace LogoMidi
