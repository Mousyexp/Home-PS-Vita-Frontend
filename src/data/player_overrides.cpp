#include "data/player_overrides.hpp"

#include <algorithm>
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
        case LaunchBackend::DaedalusX64:       return "DaedalusX64";
        case LaunchBackend::Flycast:           return "Flycast";
        case LaunchBackend::DSVita:            return "DSVita";
        case LaunchBackend::Fake08:            return "FAKE-08";
        case LaunchBackend::EmbeddedConsole: return "Home Retro";
        case LaunchBackend::EmbeddedGb: return "Home Gambatte";
        case LaunchBackend::EmbeddedGba: return "Home gpSP";
        case LaunchBackend::Azahar:            return "Azahar (3DS)";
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
                {"Adrenaline (Bubble Booter / Autorun)", LaunchBackend::AdrenalineAutorun, ""},
                {"Adrenaline Bubble", LaunchBackend::AdrenalineBubble, ""},
            };
        case PlatformKind::Ps1:
            return {
                {"Adrenaline (Bubble Booter / Autorun)", LaunchBackend::AdrenalineAutorun, ""},
                {"RetroArch (pcsx_rearmed)", LaunchBackend::RetroArch, "pcsx_rearmed_libretro"},
                {"Emu4Vita++ (pcsx_rearmed)", LaunchBackend::Emu4VitaPlus, "pcsx_rearmed"},
            };
        case PlatformKind::Gba:
            return {
                {"RetroArch (gpsp)", LaunchBackend::RetroArch, "gpsp_libretro"},
                {"Emu4Vita++ (gpsp)", LaunchBackend::Emu4VitaPlus, "gpsp"},
                {"Emu4Vita++ (mGBA)", LaunchBackend::Emu4VitaPlus, "mgba"},
                {"RetroArch (mGBA)", LaunchBackend::RetroArch, "mgba_libretro"},
#ifdef HOME_GBA
                {"Home gpSP (built-in .gba)", LaunchBackend::EmbeddedGba, ""},
#endif
            };
        case PlatformKind::GbGbc:
            return {
#ifdef HOME_GB
                {"Home Gambatte (.gb / .gbc)",LaunchBackend::EmbeddedGb,""},
#endif
                {"RetroArch (gambatte)", LaunchBackend::RetroArch, "gambatte_libretro"},
                {"Emu4Vita++ (gambatte)", LaunchBackend::Emu4VitaPlus, "gambatte"},
                {"Emu4Vita++ (mGBA)", LaunchBackend::Emu4VitaPlus, "mgba"},
            };
        case PlatformKind::Snes:
            return {
#ifdef HOME_CONSOLES
                {"Home Snes9x 2005",LaunchBackend::EmbeddedConsole,""},
#endif
                {"RetroArch (snes9x2005)", LaunchBackend::RetroArch, "snes9x2005_libretro"},
                {"Emu4Vita++ (Chimera SNES)", LaunchBackend::Emu4VitaPlus, "chimerasnes"},
                {"Emu4Vita++ (Supafaust)", LaunchBackend::Emu4VitaPlus, "mednafen_supafaust"},
            };
        case PlatformKind::Nes:
            return {
#ifdef HOME_CONSOLES
                {"Home FCEUmm",LaunchBackend::EmbeddedConsole,""},
#endif
                {"RetroArch (fceumm)", LaunchBackend::RetroArch, "fceumm_libretro"},
                {"Emu4Vita++ (fceumm)", LaunchBackend::Emu4VitaPlus, "fceumm"},
                {"Emu4Vita++ (Nestopia)", LaunchBackend::Emu4VitaPlus, "nestopia"},
                {"RetroArch (quicknes)", LaunchBackend::RetroArch, "quicknes_libretro"},
            };
        case PlatformKind::N64:
            return {
                {"DaedalusX64 (Standalone)", LaunchBackend::DaedalusX64, ""},
                {"RetroArch (mupen64plus)", LaunchBackend::RetroArch, "mupen64plus_next_libretro"},
            };
        case PlatformKind::Genesis:
            return {
#ifdef HOME_CONSOLES
                {"Home Genesis Plus GX",LaunchBackend::EmbeddedConsole,""},
#endif
                {"RetroArch (Genesis Plus GX)", LaunchBackend::RetroArch, "genesis_plus_gx_libretro"},
                {"Emu4Vita++ (Genesis Plus GX)", LaunchBackend::Emu4VitaPlus, "genesis_plus_gx"},
                {"Emu4Vita++ (Genesis Plus GX Wide)", LaunchBackend::Emu4VitaPlus, "genesis_plus_gx_wide"},
            };
        case PlatformKind::Nds:
            return {{"DSVita (Standalone)", LaunchBackend::DSVita, ""}};
        case PlatformKind::N3ds:
            return {{"Azahar (3DS Standalone)", LaunchBackend::Azahar, ""}};
        case PlatformKind::Dreamcast:
            return {{"Flycast (Standalone)", LaunchBackend::Flycast, ""}};
        case PlatformKind::Pico8:
            return {{"FAKE-08 (Standalone)", LaunchBackend::Fake08, ""}};
        default:
            return {
                {"RetroArch (gambatte)", LaunchBackend::RetroArch, "gambatte_libretro"},
                {"Emu4Vita++ (gambatte)", LaunchBackend::Emu4VitaPlus, "gambatte"},
            };
    }
}

const char* adrenaline_driver_name(uint8_t driver) {
    switch (driver) {
        case 1:  return "Inferno";
        case 2:  return "March33";
        default: return "NP9660";
    }
}

const char* adrenaline_cpu_name(uint8_t cpu_speed) {
    return (cpu_speed == 6) ? "333/166 MHz" : "Default";
}

const char* adrenaline_high_mem_name(uint8_t high_mem) {
    switch (high_mem) {
        case 1:  return "Enable";
        case 2:  return "Disable";
        default: return "Default";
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
        // Format: game_id|backend_int|core_name[|drv,cpu,hm]
        auto p1 = line.find('|');
        if (p1 == std::string::npos) continue;
        auto p2 = line.find('|', p1 + 1);
        if (p2 == std::string::npos) continue;
        auto p3 = line.find('|', p2 + 1);
        std::string gid = line.substr(0, p1);
        std::string bstr = line.substr(p1 + 1, p2 - p1 - 1);
        std::string core = (p3 == std::string::npos) ? line.substr(p2 + 1)
                                                     : line.substr(p2 + 1, p3 - p2 - 1);
        try {
            int bi = std::stoi(bstr);
            if (bi >= 0 && bi <= 13 && !gid.empty()) {
                PlayerOverride ov;
                ov.backend = static_cast<LaunchBackend>(bi);
                ov.core_name = core;
                if (p3 != std::string::npos) {
                    std::string extra = line.substr(p3 + 1);
                    int d = 0, c = 0, h = 0;
                    if (std::sscanf(extra.c_str(), "%d,%d,%d", &d, &c, &h) == 3) {
                        ov.adrenaline_driver = static_cast<uint8_t>(std::clamp(d, 0, 2));
                        ov.adrenaline_cpu = static_cast<uint8_t>(c == 6 ? 6 : 0);
                        ov.adrenaline_high_mem = static_cast<uint8_t>(std::clamp(h, 0, 2));
                    }
                }
                map[gid] = std::move(ov);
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
        ofs << gid << '|' << static_cast<int>(ov.backend) << '|' << ov.core_name;
        if (ov.adrenaline_driver != 0 || ov.adrenaline_cpu != 0 || ov.adrenaline_high_mem != 0) {
            ofs << '|' << static_cast<int>(ov.adrenaline_driver) << ','
                << static_cast<int>(ov.adrenaline_cpu) << ','
                << static_cast<int>(ov.adrenaline_high_mem);
        }
        ofs << '\n';
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

void apply_player_overrides(LibraryData& lib, const PlayerOverrideMap& overrides) {
    auto apply_one = [&](GameItem& g) {
        auto it = overrides.find(g.id);
        if (it == overrides.end()) return;
        g.backend = it->second.backend;
        g.core_name = it->second.core_name;
        g.adrenaline_driver = it->second.adrenaline_driver;
        g.adrenaline_cpu = it->second.adrenaline_cpu;
        g.adrenaline_high_mem = it->second.adrenaline_high_mem;
        switch (g.backend) {
            case LaunchBackend::EmbeddedConsole:
            case LaunchBackend::EmbeddedGb:
            case LaunchBackend::EmbeddedGba: g.title_id.clear(); break;
            case LaunchBackend::RetroArch:         g.title_id = "RETROVITA"; break;
            case LaunchBackend::Emu4VitaPlus:      g.title_id = "EMU4VPLUS"; break;
            case LaunchBackend::AdrenalineAutorun: g.title_id = "PSPEMUCFW"; break;
            case LaunchBackend::DaedalusX64:       g.title_id = "DEDALOX64"; break;
            case LaunchBackend::Flycast:           g.title_id = "FLYCASTDC"; break;
            case LaunchBackend::DSVita:            g.title_id = "DSVITA000"; break;
            case LaunchBackend::Fake08:            g.title_id = "FAKE00008"; break;
            case LaunchBackend::Azahar:            g.title_id = "AZAHARPSV"; break;
            default: break;
        }
    };
    for (auto& g : lib.games) apply_one(g);
    for (auto& h : lib.home_items) {
        if (!h.is_folder) apply_one(h);
    }
}

}  // namespace cocoon
