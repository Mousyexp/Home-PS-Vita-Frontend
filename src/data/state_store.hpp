#pragma once

#include <string>

#include "core/types.hpp"

namespace cocoon {

// Atomic persistence for launcher settings and exact cursor/folder/page state across game launches.
bool save_settings_and_state(const std::string& dir_path,
                             const LauncherSettings& settings,
                             const SavedSessionState& state);

bool load_settings_and_state(const std::string& dir_path,
                             LauncherSettings& settings,
                             SavedSessionState& state);

}  // namespace cocoon
