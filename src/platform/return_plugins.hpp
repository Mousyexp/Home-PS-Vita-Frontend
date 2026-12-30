#pragma once

#include <string>
#include <utility>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

// Inspect taiHEN config text to detect installed return-to-launcher plugins.
// Supports Fanatiikon/vita-auto-launcher OR jimbob4000/Vita-Return-to-Launcher — NEVER both at once!
ReturnPluginStatus detect_return_plugin_from_tai_config(const std::string& tai_config_text);

const char* return_plugin_status_label(ReturnPluginStatus status);

// Parse VitaAutoLauncher played.txt lines ("TITLEID seconds").
std::vector<std::pair<std::string, int>> parse_val_played_log(const std::string& content);

}  // namespace cocoon
