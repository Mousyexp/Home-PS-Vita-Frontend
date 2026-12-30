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
    uint8_t adrenaline_driver = 0;    // 0=NP9660, 1=Inferno, 2=March33
    uint8_t adrenaline_cpu = 0;       // 0=Default, 6=333/166 MHz
    uint8_t adrenaline_high_mem = 0;  // 0=Default, 1=Enable, 2=Disable
};

using PlayerOverrideMap = std::unordered_map<std::string, PlayerOverride>;

// Returns valid emulator/player backends for a given platform on PS Vita.
std::vector<PlayerChoice> available_players_for_platform(PlatformKind platform);

const char* launch_backend_display_name(LaunchBackend backend);
const char* adrenaline_driver_name(uint8_t driver);
const char* adrenaline_cpu_name(uint8_t cpu_speed);
const char* adrenaline_high_mem_name(uint8_t high_mem);

PlayerOverrideMap load_player_overrides(const std::string& data_root);
bool save_player_overrides(const std::string& data_root, const PlayerOverrideMap& overrides);
void apply_player_overrides(LibraryData& lib, const PlayerOverrideMap& overrides);

}  // namespace cocoon
