#include "data/player_overrides.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cocoon {

const char* launch_backend_display_name(LaunchBackend backend) {
    switch (backend) {
        case LaunchBackend::VitaApp:           return "Native Vita";
        case LaunchBackend::AdrenalineBubble:  return "Adrenaline Bubble";
        case LaunchBackend::AdrenalineAutorun: return "Adrenaline (Autorun)";
        case LaunchBackend::RetroArch:         return "RetroArch";
        case LaunchBackend::Emu4VitaPlus:      return "Emu4Vita++";
        case LaunchBackend::MockSimulated:     return "Mock Simulated";
    }
    return "Default";
}

std::vector<PlayerChoice> available_players_for_platform(PlatformKind platform) {
    switch (platform) {
        case PlatformKind::PsVita:
        case PlatformKind::Homebrew:
            return {{"Native Vita (psgm:play)", LaunchBackend::VitaApp, ""}};
        case PlatformKind::Psp:
            return {
                {"Adrenaline (Autorun)", LaunchBackend::AdrenalineAutorun, ""},
                {"Adrenaline Bubble", LaunchBackend::AdrenalineBubble, ""},
            };
        case PlatformKind::Ps1:
            return {
                {"Adrenaline (Autorun)", LaunchBackend::AdrenalineAutorun, ""},
                {"RetroArch (pcsx_rearmed)", LaunchBackend::RetroArch, "pcsx_rearmed_libretro"},
                {"Emu4Vita++ (pcsx_rearmed)", LaunchBackend::Emu4VitaPlus, "pcsx_rearmed"},
            };
        case PlatformKind::Gba:
            return {
                {"RetroArch (gpsp)", LaunchBackend::RetroArch, "gpsp_libretro"},
                {"Emu4Vita++ (gpsp)", LaunchBackend::Emu4VitaPlus, "gpsp"},
                {"RetroArch (mgba)", LaunchBackend::RetroArch, "mgba_libretro"},
            };
        case PlatformKind::Snes:
            return {
                {"RetroArch (snes9x2005)", LaunchBackend::RetroArch, "snes9x2005_libretro"},
                {"Emu4Vita++ (snes9x2005+)", LaunchBackend::Emu4VitaPlus, "snes9x2005_plus"},
            };
        case PlatformKind::Nes:
            return {
                {"RetroArch (fceumm)", LaunchBackend::RetroArch, "fceumm_libretro"},
                {"Emu4Vita++ (fceumm)", LaunchBackend::Emu4VitaPlus, "fceumm"},
                {"RetroArch (quicknes)", LaunchBackend::RetroArch, "quicknes_libretro"},
            };
        case PlatformKind::N64:
            return {
                {"RetroArch (mupen64plus)", LaunchBackend::RetroArch, "mupen64plus_next_libretro"},
            };
        default:
            return {
                {"RetroArch (gambatte)", LaunchBackend::RetroArch, "gambatte_libretro"},
                {"Emu4Vita++ (gambatte)", LaunchBackend::Emu4VitaPlus, "gambatte"},
            };
    }
}

PlayerOverrideMap load_player_overrides(const std::string& data_root) {
    PlayerOverrideMap map;
    std::ifstream ifs(data_root + "/players.ini");
    if (!ifs) return map;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        // Format: game_id|backend_int|core_name
        auto p1 = line.find('|');
        if (p1 == std::string::npos) continue;
        auto p2 = line.find('|', p1 + 1);
        if (p2 == std::string::npos) continue;
        std::string gid = line.substr(0, p1);
        std::string bstr = line.substr(p1 + 1, p2 - p1 - 1);
        std::string core = line.substr(p2 + 1);
        try {
            int bi = std::stoi(bstr);
            if (bi >= 0 && bi <= 5 && !gid.empty()) {
                map[gid] = PlayerOverride{static_cast<LaunchBackend>(bi), core};
            }
        } catch (...) {
            continue;
        }
    }
    return map;
}

bool save_player_overrides(const std::string& data_root, const PlayerOverrideMap& overrides) {
    std::error_code ec;
    std::filesystem::create_directories(data_root, ec);
    const std::string tmp = data_root + "/players.ini.tmp";
    const std::string dst = data_root + "/players.ini";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    for (const auto& [gid, ov] : overrides) {
        ofs << gid << '|' << static_cast<int>(ov.backend) << '|' << ov.core_name << '\n';
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

void apply_player_overrides(LibraryData& lib, const PlayerOverrideMap& overrides) {
    for (auto& g : lib.games) {
        auto it = overrides.find(g.id);
        if (it == overrides.end()) continue;
        g.backend = it->second.backend;
        if (!it->second.core_name.empty()) g.core_name = it->second.core_name;
        if (g.backend == LaunchBackend::RetroArch) g.title_id = "RETROVITA";
        else if (g.backend == LaunchBackend::Emu4VitaPlus) g.title_id = "EMU4VPLUS";
        else if (g.backend == LaunchBackend::AdrenalineAutorun) g.title_id = "PSPEMUCFW";
    }
    for (auto& h : lib.home_items) {
        if (h.is_folder) continue;
        auto it = overrides.find(h.id);
        if (it == overrides.end()) continue;
        h.backend = it->second.backend;
        if (!it->second.core_name.empty()) h.core_name = it->second.core_name;
    }
}

}  // namespace cocoon
