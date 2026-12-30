#include "data/library.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

#include "core/config.hpp"
#include "data/psp_media.hpp"
#include "data/sfo_parser.hpp"

#ifdef __vita__
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#endif

namespace cocoon {

namespace fs = std::filesystem;

const GameItem* LibraryData::find_game(const std::string& id) const {
    for (const auto& g : games) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

GameItem* LibraryData::find_game_mut(const std::string& id) {
    for (auto& g : games) {
        if (g.id == id) return &g;
    }
    return nullptr;
}

const FolderItem* LibraryData::find_folder(const std::string& id) const {
    for (const auto& f : folders) {
        if (f.id == id) return &f;
    }
    return nullptr;
}

std::vector<const GameItem*> LibraryData::items_in_folder(const std::string& folder_id) const {
    std::vector<const GameItem*> out;
    const auto* f = find_folder(folder_id);
    if (!f) return out;
    for (const auto& gid : f->item_ids) {
        if (const auto* g = find_game(gid)) out.push_back(g);
    }
    return out;
}

namespace {

void rebuild_smart_folders(LibraryData& lib, const std::string& asset_root) {
    lib.folders.clear();
    lib.home_items.clear();

    struct BucketDef {
        std::string id;
        std::string name;
        PlatformKind kind;
        Color color;
        std::string icon;
        std::string cover_tag;
    };
    const std::vector<BucketDef> defs = {
        {"smart_favorites", "Favorites", PlatformKind::Other, Color::from_hex(0xF5B642), "star", "n64_gold"},
        {"smart_psvita",    "PS Vita",   PlatformKind::PsVita, Color::from_hex(0x4F8EF7), "psvita", "vita_blue"},
        {"smart_homebrew",  "Homebrew",  PlatformKind::Homebrew, Color::from_hex(0x4EC9A2), "gamepad", "nes_mint"},
        {"smart_psp",       "PSP",       PlatformKind::Psp, Color::from_hex(0x7B8BB2), "psp", "psp_slate"},
        {"smart_ps1",       "PS1",       PlatformKind::Ps1, Color::from_hex(0xE68A4C), "ps1", "ps1_amber"},
        {"smart_gba",       "GBA",       PlatformKind::Gba, Color::from_hex(0x9E6CF2), "gba", "gba_violet"},
        {"smart_snes",      "SNES",      PlatformKind::Snes, Color::from_hex(0xE6648A), "snes", "snes_coral"},
        {"smart_nes",       "NES",       PlatformKind::Nes, Color::from_hex(0x48C2A8), "nes", "nes_mint"},
    };

    for (const auto& d : defs) {
        FolderItem f;
        f.id = d.id;
        f.name = d.name;
        f.platform_filter = d.kind;
        f.smart = true;
        f.badge_color = d.color;
        f.icon_name = d.icon;

        for (const auto& g : lib.games) {
            bool match = (d.id == "smart_favorites") ? g.favorite : (g.platform == d.kind);
            if (match) f.item_ids.push_back(g.id);
        }
        if (f.item_ids.empty()) continue;

        lib.folders.push_back(f);

        GameItem tile;
        tile.id = f.id;
        tile.title = f.name;
        tile.subtitle = std::to_string(f.item_ids.size()) + (f.item_ids.size() == 1 ? " title" : " titles");
        tile.description = "Smart Folder grouping " + f.name + " games.";
        tile.platform = d.kind;
        tile.accent_color = d.color;
        tile.cover_path = asset_root + "/placeholders/cover_" + d.cover_tag + ".png";
        tile.hero_path = asset_root + "/placeholders/hero_" + d.cover_tag + ".png";
        tile.is_folder = true;
        tile.folder_id = f.id;
        lib.home_items.push_back(std::move(tile));
    }

    // Also pin favorite/featured games directly onto Home so both folders and direct game tiles are testable.
    int direct_count = 0;
    for (const auto& g : lib.games) {
        if (g.favorite || direct_count < 6) {
            lib.home_items.push_back(g);
            ++direct_count;
            if (direct_count >= 8) break;
        }
    }
}

#ifdef __vita__
std::string to_lower_str(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

PlatformKind infer_platform_from_db(const std::string& db_name, const std::string& file_path) {
    std::string l = to_lower_str(db_name + " " + file_path);
    if (l.find("game boy advance") != std::string::npos || l.find(".gba") != std::string::npos)
        return PlatformKind::Gba;
    if (l.find("super nintendo") != std::string::npos || l.find(".sfc") != std::string::npos ||
        l.find(".smc") != std::string::npos)
        return PlatformKind::Snes;
    if (l.find("nintendo entertainment") != std::string::npos || l.find(".nes") != std::string::npos)
        return PlatformKind::Nes;
    if (l.find("nintendo 64") != std::string::npos || l.find(".n64") != std::string::npos ||
        l.find(".z64") != std::string::npos)
        return PlatformKind::N64;
    if (l.find("playstation") != std::string::npos || l.find(".chd") != std::string::npos ||
        l.find(".cue") != std::string::npos)
        return PlatformKind::Ps1;
    return PlatformKind::Other;
}
#endif

}  // namespace

LibraryData build_mock_library(const std::string& asset_root) {
    LibraryData lib;
    lib.using_mock_data = true;

    auto add = [&](std::string id, std::string title, PlatformKind plat, LaunchBackend backend,
                   std::string tid, std::string rom, std::string core, std::string tag,
                   Color col, std::string year, std::string genre, std::string desc,
                   int secs, int tr_have, int tr_tot, bool fav, bool comp) {
        GameItem g;
        g.id = std::move(id);
        g.title = std::move(title);
        g.subtitle = platform_short_name(plat);
        g.description = std::move(desc);
        g.release_year = std::move(year);
        g.genre = std::move(genre);
        g.platform = plat;
        g.backend = backend;
        g.title_id = std::move(tid);
        g.rom_path = std::move(rom);
        g.core_name = std::move(core);
        g.cover_path = asset_root + "/placeholders/cover_" + tag + ".png";
        g.hero_path = asset_root + "/placeholders/hero_" + tag + ".png";
        g.accent_color = col;
        g.playtime_seconds = secs;
        g.trophies_earned = tr_have;
        g.trophies_total = tr_tot;
        g.favorite = fav;
        g.completed = comp;
        lib.games.push_back(std::move(g));
    };

    add("PCSA00011", "Gravity Drift", PlatformKind::PsVita, LaunchBackend::VitaApp,
        "PCSA00011", "", "", "vita_blue", Color::from_hex(0x4F8EF7), "2012", "Action Adventure",
        "Placeholder Vita title testing native psgm:play launch, hero vignette, and Trophy progress.",
        48200, 34, 40, true, false);
    add("PCSE00120", "Midnight Persona", PlatformKind::PsVita, LaunchBackend::VitaApp,
        "PCSE00120", "", "", "vita_blue", Color::from_hex(0x63A0FF), "2012", "JRPG",
        "Placeholder Vita RPG showcasing multi-row grid, Single-Screen Game Info tabs, and playtime stats.",
        132600, 50, 50, true, true);
    add("PCSB00240", "Wipeout Pulse 2048", PlatformKind::PsVita, LaunchBackend::VitaApp,
        "PCSB00240", "", "", "vita_blue", Color::from_hex(0x3B7CE8), "2012", "Racing",
        "High-speed futuristic anti-gravity racer placeholder for Vita launch & return testing.",
        19400, 18, 31, false, false);
    add("VITASHELL", "VitaShell", PlatformKind::Homebrew, LaunchBackend::VitaApp,
        "VITASHELL", "", "", "nes_mint", Color::from_hex(0x4EC9A2), "2026", "Utility",
        "Essential PS Vita file manager, FTP/USB server, and VPK installer.",
        9800, 0, 0, true, false);
    add("EMU4VPLUS", "Emu4Vita++", PlatformKind::Homebrew, LaunchBackend::VitaApp,
        "EMU4VPLUS", "", "", "nes_mint", Color::from_hex(0x39B596), "2026", "Emulator",
        "Modern libretro frontend for PS Vita with URI core+ROM launching.",
        6400, 0, 0, false, false);
    add("PSP:ULUS10566", "Valkyria Tactics", PlatformKind::Psp, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/ISO/ValkyriaTactics.iso", "", "psp_slate", Color::from_hex(0x7B8BB2),
        "2010", "Strategy RPG",
        "Placeholder PSP ISO testing Adrenaline Autorun bubble-less boot and saved state restore.",
        31500, 0, 0, true, false);
    add("PSP:ULUS10391", "Ridge Portable", PlatformKind::Psp, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/ISO/RidgePortable.cso", "", "psp_slate", Color::from_hex(0x6E7DA6),
        "2006", "Arcade Racing",
        "Compressed CSO PSP title testing smooth Cover Flow & Docket navigation.",
        14200, 0, 0, false, false);
    add("PS1:SLUS00594", "Symphony Castle", PlatformKind::Ps1, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/PSP/GAME/SLUS00594/EBOOT.PBP", "", "ps1_amber", Color::from_hex(0xE68A4C),
        "1997", "Metroidvania",
        "PS1 EBOOT.PBP placeholder testing PARAM.SFO extraction and Adrenaline PSX launching.",
        52900, 0, 0, true, true);
    add("PS1:SCUS94163", "Tactical Espionage", PlatformKind::Ps1, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/psx/TacticalEspionage.chd", "pcsx_rearmed_libretro", "ps1_amber",
        Color::from_hex(0xD97B3E), "1998", "Stealth Action",
        "PS1 CHD placeholder routed through RetroArch pcsx_rearmed_libretro.",
        22100, 0, 0, false, false);
    add("GBA:fusion", "Metroid Orbit", PlatformKind::Gba, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/gba/MetroidOrbit.gba", "gpsp_libretro", "gba_violet",
        Color::from_hex(0x9E6CF2), "2002", "Action Exploration",
        "GBA ROM placeholder launched via RetroArch gpsp_libretro URI.",
        27300, 22, 30, true, false);
    add("GBA:minish", "Cap of Seasons", PlatformKind::Gba, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/gba/CapOfSeasons.gba", "gpsp_libretro", "gba_violet",
        Color::from_hex(0x8857DB), "2004", "Action RPG",
        "GBA adventure placeholder showcasing smart folder grouping and favorites.",
        18600, 14, 25, false, false);
    add("SNES:chrono", "Chrono Epoch", PlatformKind::Snes, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/snes/ChronoEpoch.sfc", "snes9x2005_libretro", "snes_coral",
        Color::from_hex(0xE6648A), "1995", "Classic JRPG",
        "SNES classic placeholder routed to snes9x2005_libretro.",
        61400, 40, 40, true, true);
    add("NES:stars", "Starlight Knight", PlatformKind::Nes, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/nes/StarlightKnight.nes", "fceumm_libretro", "nes_mint",
        Color::from_hex(0x48C2A8), "1990", "Platformer",
        "8-bit NES placeholder routed to fceumm_libretro.",
        7900, 8, 12, false, false);

    rebuild_smart_folders(lib, asset_root);
    return lib;
}

LibraryData scan_library(const std::string& asset_root, const std::string& data_root, bool force_mock) {
    if (force_mock) {
        return build_mock_library(asset_root);
    }

#ifndef __vita__
    (void)data_root;
    return build_mock_library(asset_root);
#else
    LibraryData lib;
    lib.using_mock_data = false;
    const std::string psp_cache = data_root + "/cache/psp";

    auto file_exists = [](const std::string& p) -> bool {
        SceIoStat st{};
        return sceIoGetstat(p.c_str(), &st) >= 0;
    };

    // 1. Scan installed PS Vita apps / homebrew / cartridges across ux0:app, ur0:app, gro0:app
    const char* app_roots[] = {"ux0:app", "ur0:app", "gro0:app"};
    for (const char* root : app_roots) {
        SceUID dfd = sceIoDopen(root);
        if (dfd < 0) continue;
        SceIoDirent ent{};
        while (sceIoDread(dfd, &ent) > 0) {
            if (ent.d_name[0] == '.') continue;
            std::string tid = ent.d_name;
            if (tid.size() != 9 || tid == config::kTitleId) continue;

            std::string app_dir = std::string(root) + "/" + tid;
            SfoInfo sfo;
            if (!parse_sfo_file(app_dir + "/sce_sys/param.sfo", sfo)) continue;

            GameItem g;
            g.id = tid;
            g.title = sfo.title.empty() ? tid : sfo.title;
            g.title_id = tid;
            g.backend = LaunchBackend::VitaApp;
            bool retail = (tid.rfind("PCSA", 0) == 0 || tid.rfind("PCSB", 0) == 0 ||
                           tid.rfind("PCSC", 0) == 0 || tid.rfind("PCSD", 0) == 0 ||
                           tid.rfind("PCSE", 0) == 0 || tid.rfind("PCSG", 0) == 0 ||
                           tid.rfind("PCSH", 0) == 0);
            g.platform = retail ? PlatformKind::PsVita : PlatformKind::Homebrew;
            g.subtitle = std::string(platform_short_name(g.platform)) +
                         (sfo.app_ver.empty() ? "" : (" v" + sfo.app_ver));
            g.description = "Installed PS Vita title (" + tid + ")";
            g.accent_color = retail ? Color::from_hex(0x4F8EF7) : Color::from_hex(0x4EC9A2);

            std::string icon0 = app_dir + "/sce_sys/icon0.png";
            std::string bg0 = app_dir + "/sce_sys/livearea/contents/bg.png";
            g.cover_path = file_exists(icon0)
                ? icon0
                : (asset_root + (retail ? "/placeholders/cover_vita_blue.png" : "/placeholders/cover_nes_mint.png"));
            g.hero_path = file_exists(bg0)
                ? bg0
                : (asset_root + (retail ? "/placeholders/hero_vita_blue.png" : "/placeholders/hero_nes_mint.png"));
            lib.games.push_back(std::move(g));
        }
        sceIoDclose(dfd);
    }

    // 2. Scan PSP ISO/CSO files under ux0:pspemu/ISO (with ISO-9660 embedded PARAM.SFO/ICON0/PIC1 extraction)
    {
        SceUID dfd = sceIoDopen("ux0:pspemu/ISO");
        if (dfd >= 0) {
            SceIoDirent ent{};
            while (sceIoDread(dfd, &ent) > 0) {
                std::string name = ent.d_name;
                std::string low = to_lower_str(name);
                if (low.size() < 5) continue;
                bool is_iso = (low.substr(low.size() - 4) == ".iso");
                bool is_cso = (low.substr(low.size() - 4) == ".cso");
                if (!is_iso && !is_cso) continue;

                std::string full_path = "ux0:pspemu/ISO/" + name;
                std::string stem = name.substr(0, name.size() - 4);
                ExtractedPspMedia media{};
                if (is_iso) {
                    extract_iso_psp_media(full_path, psp_cache, stem, media);
                }

                GameItem g;
                g.id = "PSP:" + name;
                g.title = !media.sfo.title.empty() ? media.sfo.title : stem;
                g.subtitle = "PSP (Adrenaline)";
                g.description = "PSP image in ux0:pspemu/ISO/";
                g.platform = PlatformKind::Psp;
                g.backend = LaunchBackend::AdrenalineAutorun;
                g.title_id = !media.sfo.title_id.empty() ? media.sfo.title_id : "PSPEMUCFW";
                g.rom_path = full_path;
                g.cover_path = !media.icon0_path.empty() ? media.icon0_path
                                                         : (asset_root + "/placeholders/cover_psp_slate.png");
                g.hero_path = !media.pic1_path.empty() ? media.pic1_path
                                                       : (asset_root + "/placeholders/hero_psp_slate.png");
                g.accent_color = Color::from_hex(0x7B8BB2);
                lib.games.push_back(std::move(g));
            }
            sceIoDclose(dfd);
        }
    }

    // 3. Scan PS1/PSP EBOOT.PBP under ux0:pspemu/PSP/GAME (with embedded PARAM.SFO/ICON0/PIC1 extraction)
    {
        SceUID dfd = sceIoDopen("ux0:pspemu/PSP/GAME");
        if (dfd >= 0) {
            SceIoDirent ent{};
            while (sceIoDread(dfd, &ent) > 0) {
                if (ent.d_name[0] == '.') continue;
                std::string folder = ent.d_name;
                if (folder == "BOOT") continue;
                std::string pbp = "ux0:pspemu/PSP/GAME/" + folder + "/EBOOT.PBP";
                if (!file_exists(pbp)) continue;

                ExtractedPspMedia media{};
                extract_pbp_media(pbp, psp_cache, "pbp_" + folder, media);
                bool is_ps1 = (media.sfo.category == "ME");

                GameItem g;
                g.id = std::string(is_ps1 ? "PS1:" : "PSP:") + folder;
                g.title = !media.sfo.title.empty() ? media.sfo.title : folder;
                g.subtitle = is_ps1 ? "PS1 (Adrenaline)" : "PSP EBOOT";
                g.description = "PBP title in ux0:pspemu/PSP/GAME/" + folder;
                g.platform = is_ps1 ? PlatformKind::Ps1 : PlatformKind::Psp;
                g.backend = LaunchBackend::AdrenalineAutorun;
                g.title_id = !media.sfo.title_id.empty() ? media.sfo.title_id : "PSPEMUCFW";
                g.rom_path = pbp;
                g.cover_path = !media.icon0_path.empty()
                    ? media.icon0_path
                    : (asset_root + (is_ps1 ? "/placeholders/cover_ps1_amber.png" : "/placeholders/cover_psp_slate.png"));
                g.hero_path = !media.pic1_path.empty()
                    ? media.pic1_path
                    : (asset_root + (is_ps1 ? "/placeholders/hero_ps1_amber.png" : "/placeholders/hero_psp_slate.png"));
                g.accent_color = is_ps1 ? Color::from_hex(0xE68A4C) : Color::from_hex(0x7B8BB2);
                lib.games.push_back(std::move(g));
            }
            sceIoDclose(dfd);
        }
    }

    // 4. Scan RetroArch .lpl playlists under ux0:data/retroarch/playlists
    {
        SceUID dfd = sceIoDopen("ux0:data/retroarch/playlists");
        if (dfd >= 0) {
            SceIoDirent ent{};
            while (sceIoDread(dfd, &ent) > 0) {
                std::string name = ent.d_name;
                if (name.size() < 5 || to_lower_str(name.substr(name.size() - 4)) != ".lpl") continue;
                std::ifstream ifs("ux0:data/retroarch/playlists/" + name);
                if (!ifs) continue;
                std::ostringstream oss;
                oss << ifs.rdbuf();
                auto entries = parse_retroarch_playlist(oss.str());
                for (const auto& e : entries) {
                    PlatformKind pk = infer_platform_from_db(e.db_name.empty() ? name : e.db_name, e.path);
                    GameItem g;
                    g.id = "RA:" + e.path;
                    g.title = e.label;
                    g.subtitle = std::string(platform_short_name(pk)) + " (RetroArch)";
                    g.description = "RetroArch playlist entry";
                    g.platform = pk;
                    g.backend = LaunchBackend::RetroArch;
                    g.title_id = "RETROVITA";
                    g.rom_path = e.path;
                    g.core_name = (!e.core_path.empty() && e.core_path != "DETECT")
                        ? e.core_path
                        : default_retroarch_core(pk);
                    const char* tag = (pk == PlatformKind::Gba) ? "gba_violet"
                                    : (pk == PlatformKind::Snes) ? "snes_coral"
                                    : (pk == PlatformKind::Ps1) ? "ps1_amber"
                                    : "nes_mint";
                    g.cover_path = asset_root + "/placeholders/cover_" + tag + ".png";
                    g.hero_path = asset_root + "/placeholders/hero_" + tag + ".png";
                    g.accent_color = Color::from_hex(0x9E6CF2);
                    lib.games.push_back(std::move(g));
                }
            }
            sceIoDclose(dfd);
        }
    }

    if (lib.games.empty()) {
        // Fresh Vita3K / empty storage: automatically provide mock library so UI is immediately testable!
        return build_mock_library(asset_root);
    }

    std::sort(lib.games.begin(), lib.games.end(), [](const GameItem& a, const GameItem& b) {
        return a.title < b.title;
    });
    rebuild_smart_folders(lib, asset_root);
    return lib;
#endif
}

}  // namespace cocoon
