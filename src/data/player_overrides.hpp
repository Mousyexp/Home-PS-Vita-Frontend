#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/types.hpp"
#include "data/library.hpp"

namespace cocoon {

struct PlayerChoice {
    std::string label;
    LaunchBackend backend = LaunchBackend::VitaApp;
    std::string core_name;
};

struct PlayerOverride {
    LaunchBackend backend = LaunchBackend::VitaApp;
    std::string core_name;
};

using PlayerOverrideMap = std::unordered_map<std::string, PlayerOverride>;

// Returns valid emulator/player backends for a given platform on PS Vita.
std::vector<PlayerChoice> available_players_for_platform(PlatformKind platform);

const char* launch_backend_display_name(LaunchBackend backend);

PlayerOverrideMap load_player_overrides(const std::string& data_root);
bool save_player_overrides(const std::string& data_root, const PlayerOverrideMap& overrides);
void apply_player_overrides(LibraryData& lib, const PlayerOverrideMap& overrides);

}  // namespace cocoon
