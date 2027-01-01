#include "data/library.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <unordered_map>
#include <string_view>
#include <unordered_set>

#include "core/config.hpp"
#include "data/psp_media.hpp"
#include "data/rom_scanner.hpp"
#include "data/sfo_parser.hpp"

#ifdef __vita__
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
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
    out.reserve(f->item_ids.size());
    if(f->item_ids.size()>=32 && games.size()>=64){
        // Keep the index local so rescans cannot leave dangling views.
        std::unordered_map<std::string_view,const GameItem*> index;
        index.reserve(games.size());
        for(const auto& game:games)index.emplace(game.id,&game);
        for(const auto& id:f->item_ids){
            auto it=index.find(id);
            if(it!=index.end())out.push_back(it->second);
        }
        return out;
    }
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
        {"smart_favorites", "Favorites", PlatformKind::Other,     Color::from_hex(0xFF5D73), "star",      "snes_coral"},
        {"smart_psvita",    "PS Vita",   PlatformKind::PsVita,    Color::from_hex(0x4F92FF), "psvita",    "vita_blue"},
        {"smart_homebrew",  "Homebrew",  PlatformKind::Homebrew,  Color::from_hex(0x2AD89A), "gamepad",   "nes_mint"},
        {"smart_psp",       "PSP",       PlatformKind::Psp,       Color::from_hex(0x6E85D8), "psp",       "psp_slate"},
        {"smart_ps1",       "PS1",       PlatformKind::Ps1,       Color::from_hex(0xFF9642), "ps1",       "ps1_amber"},
        {"smart_gba",       "GBA",       PlatformKind::Gba,       Color::from_hex(0x9C6CFF), "gba",       "gba_violet"},
        {"smart_gbgbc",     "GB/GBC",    PlatformKind::GbGbc,     Color::from_hex(0x36D99C), "gbc",       "nes_mint"},
        {"smart_snes",      "SNES",      PlatformKind::Snes,      Color::from_hex(0xEE64B4), "snes",      "snes_coral"},
        {"smart_nes",       "NES",       PlatformKind::Nes,       Color::from_hex(0xFF6A6A), "nes",       "snes_coral"},
        {"smart_n64",       "N64",       PlatformKind::N64,       Color::from_hex(0xF6B93B), "n64",       "n64_gold"},
        {"smart_genesis",   "Genesis",   PlatformKind::Genesis,   Color::from_hex(0x4A88F5), "genesis",   "vita_blue"},
        {"smart_nds",       "NDS",       PlatformKind::Nds,       Color::from_hex(0x52B2FF), "nds",       "vita_blue"},
        {"smart_n3ds",      "3DS",       PlatformKind::N3ds,      Color::from_hex(0xFF5D78), "n3ds",      "snes_coral"},
        {"smart_dreamcast", "Dreamcast", PlatformKind::Dreamcast, Color::from_hex(0xFF8C42), "dreamcast", "ps1_amber"},
        {"smart_pico8",     "PICO-8",    PlatformKind::Pico8,     Color::from_hex(0xFF6B9D), "pico8",     "snes_coral"},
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
    if (l.find("game boy") != std::string::npos || l.find(".gbc") != std::string::npos ||
        l.find(".gb") != std::string::npos)
        return PlatformKind::GbGbc;
    if (l.find("super nintendo") != std::string::npos || l.find(".sfc") != std::string::npos ||
        l.find(".smc") != std::string::npos)
        return PlatformKind::Snes;
    if (l.find("nintendo entertainment") != std::string::npos || l.find(".nes") != std::string::npos)
        return PlatformKind::Nes;
    if (l.find("nintendo 64") != std::string::npos || l.find(".n64") != std::string::npos ||
        l.find(".z64") != std::string::npos)
        return PlatformKind::N64;
    if (l.find("mega drive") != std::string::npos || l.find("genesis") != std::string::npos ||
        l.find(".md") != std::string::npos || l.find(".gen") != std::string::npos)
        return PlatformKind::Genesis;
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
        "VITASHELL", "", "", "nes_mint", Color::from_hex(0x2AD89A), "2026", "Utility",
        "Essential PS Vita file manager, FTP/USB server, and VPK installer.",
        9800, 0, 0, true, false);
    add("EMU4VPLUS", "Emu4Vita++", PlatformKind::Homebrew, LaunchBackend::VitaApp,
        "EMU4VPLUS", "", "", "nes_mint", Color::from_hex(0x18B884), "2026", "Emulator",
        "Modern libretro frontend for PS Vita with URI core+ROM launching.",
        6400, 0, 0, false, false);
    add("PSP:ULUS10566", "Valkyria Tactics", PlatformKind::Psp, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/ISO/ValkyriaTactics.iso", "", "psp_slate", Color::from_hex(0x6E85D8),
        "2010", "Strategy RPG",
        "Placeholder PSP ISO testing Adrenaline Bubble Booter (boot.bin) and saved state restore.",
        31500, 0, 0, true, false);
    add("PSP:ULUS10391", "Ridge Portable", PlatformKind::Psp, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/ISO/RidgePortable.cso", "", "psp_slate", Color::from_hex(0x5E74C8),
        "2006", "Arcade Racing",
        "Compressed CSO PSP title testing smooth Cover Flow & Docket navigation.",
        14200, 0, 0, false, false);
    add("PS1:SLUS00594", "Symphony Castle", PlatformKind::Ps1, LaunchBackend::AdrenalineAutorun,
        "PSPEMUCFW", "ux0:pspemu/PSP/GAME/SLUS00594/EBOOT.PBP", "", "ps1_amber", Color::from_hex(0xFF9642),
        "1997", "Metroidvania",
        "PS1 EBOOT.PBP placeholder testing PARAM.SFO extraction and Adrenaline PSX launching.",
        52900, 0, 0, true, true);
    add("PS1:SCUS94163", "Tactical Espionage", PlatformKind::Ps1, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:data/RetroFlow/ROMS/Sony - PlayStation - RetroArch/Tactical Espionage (USA).chd",
        "pcsx_rearmed_libretro", "ps1_amber", Color::from_hex(0xEB8334), "1998", "Stealth Action",
        "PS1 CHD placeholder routed through RetroArch pcsx_rearmed_libretro or Emu4Vita++.",
        22100, 0, 0, false, false);
    add("GBA:fusion", "Metroid Orbit", PlatformKind::Gba, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:data/RetroFlow/ROMS/Nintendo - Game Boy Advance/Metroid Orbit (USA).gba",
        "gpsp_libretro", "gba_violet", Color::from_hex(0x9C6CFF), "2002", "Action Exploration",
        "GBA ROM placeholder launched via RetroArch gpsp_libretro or Emu4Vita++ URI.",
        27300, 22, 30, true, false);
    add("GBA:minish", "Cap of Seasons", PlatformKind::Gba, LaunchBackend::Emu4VitaPlus,
        "EMU4VPLUS", "ux0:roms/gba/Cap of Seasons (USA).gba", "gpsp", "gba_violet",
        Color::from_hex(0x8857DB), "2004", "Action RPG",
        "GBA adventure placeholder showcasing Emu4Vita++ URI encoding and smart folders.",
        18600, 14, 25, false, false);
    add("SNES:chrono", "Chrono Epoch", PlatformKind::Snes, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/snes/Chrono Epoch (USA).sfc", "snes9x2005_libretro", "snes_coral",
        Color::from_hex(0xEE64B4), "1995", "Classic JRPG",
        "SNES classic placeholder routed to snes9x2005_libretro or Emu4Vita++ Chimera SNES.",
        61400, 40, 40, true, true);
    add("NES:stars", "Starlight Knight", PlatformKind::Nes, LaunchBackend::RetroArch,
        "RETROVITA", "ux0:roms/nes/Starlight Knight (USA).nes", "fceumm_libretro", "nes_mint",
        Color::from_hex(0x2AD89A), "1990", "Platformer",
        "8-bit NES placeholder routed to fceumm_libretro or Emu4Vita++ Nestopia.",
        7900, 8, 12, false, false);
    add("N64:ocarina", "Starfox Horizon 64", PlatformKind::N64, LaunchBackend::DaedalusX64,
        "DEDALOX64", "ux0:data/RetroFlow/ROMS/Nintendo - Nintendo 64/Starfox Horizon (USA).z64",
        "", "n64_gold", Color::from_hex(0xF6B93B), "1997", "3D Rail Shooter",
        "N64 ROM placeholder launched directly via DaedalusX64 (DEDALOX64).",
        12400, 0, 0, false, false);
    add("NDS:chronods", "Phantom Hourglass DS", PlatformKind::Nds, LaunchBackend::DSVita,
        "DSVITA000", "ux0:data/dsvita/Phantom Hourglass (USA).nds",
        "", "vita_blue", Color::from_hex(0x52B2FF), "2007", "Action Adventure",
        "NDS ROM placeholder launched directly via DSVita (DSVITA000).",
        9200, 0, 0, false, false);
    add("3DS:azahar", "Link Between Realms 3D", PlatformKind::N3ds, LaunchBackend::Azahar,
        "AZAHARPSV", "ux0:data/azahar/roms/Link Between Realms (USA).3ds",
        "", "snes_coral", Color::from_hex(0xFF5D78), "2013", "Action Adventure",
        "3DS ROM placeholder launched directly via Azahar (AZAHARPSV).",
        15800, 0, 0, false, false);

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
    const RomScanConfig scan_cfg = load_rom_scan_config(data_root);
    const std::string adr_part = scan_cfg.adrenaline_partition.empty() ? "ux0:" : scan_cfg.adrenaline_partition;

    auto file_exists = [](const std::string& p) -> bool {
        SceIoStat st{};
        return sceIoGetstat(p.c_str(), &st) >= 0;
    };

    auto is_valid_png = [](const std::string& p) -> bool {
        SceUID fd = sceIoOpen(p.c_str(), SCE_O_RDONLY, 0);
        if (fd < 0) return false;
        unsigned char sig[8]{};
        int n = sceIoRead(fd, sig, 8);
        sceIoClose(fd);
        static constexpr unsigned char kPngSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
        return n == 8 && std::memcmp(sig, kPngSig, 8) == 0;
    };

    auto pick_first_valid_png = [&](std::initializer_list<std::string> candidates) -> std::string {
        for (const auto& c : candidates) {
            if (!c.empty() && is_valid_png(c)) return c;
        }
        return {};
    };

    std::unordered_set<std::string> seen_rom_paths;
    std::unordered_set<std::string> seen_vita_tids;

    // 1. Scan installed PS Vita apps / homebrew / cartridges across ux0:app, ur0:app, gro0:app
    // IMPORTANT: Retail/PSN/NoNpDrm games encrypt ux0:app/<TID>/sce_sys/icon0.png via PFS!
    // Unencrypted icon0.png, pic0.png, and livearea/contents/bg.png live in ur0:appmeta/<TID>/!
    const char* app_roots[] = {"ux0:app", "ur0:app", "gro0:app"};
    for (const char* root : app_roots) {
        SceUID dfd = sceIoDopen(root);
        if (dfd < 0) continue;
        SceIoDirent ent{};
        while (sceIoDread(dfd, &ent) > 0) {
            if (ent.d_name[0] == '.') continue;
            std::string tid = ent.d_name;
            if (tid.size() != 9 || tid == config::kTitleId) continue;
            if (seen_vita_tids.count(tid) > 0) continue;

            std::string app_dir = std::string(root) + "/" + tid;
            std::string meta_dir = "ur0:appmeta/" + tid;

            SfoInfo sfo;
            if (!parse_sfo_file(app_dir + "/sce_sys/param.sfo", sfo) &&
                !parse_sfo_file(meta_dir + "/param.sfo", sfo)) {
                continue;
            }
            seen_vita_tids.insert(tid);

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

            std::string custom_cov = find_matching_art(
                {data_root + "/covers/vita", data_root + "/covers",
                 scan_cfg.scan_retroflow_dirs ? (retail ? "ux0:data/RetroFlow/COVERS/PS Vita" : "ux0:data/RetroFlow/COVERS/Homebrew") : ""},
                g.title, g.title, tid);
            std::string custom_bg = find_matching_art(
                {data_root + "/heroes/vita", data_root + "/heroes",
                 scan_cfg.scan_retroflow_dirs ? (retail ? "ux0:data/RetroFlow/BACKGROUNDS/PS Vita" : "ux0:data/RetroFlow/BACKGROUNDS/Homebrew") : ""},
                g.title, g.title, tid);

            std::string resolved_icon = pick_first_valid_png({
                custom_cov,
                meta_dir + "/icon0.png",
                app_dir + "/sce_sys/icon0.png",
            });
            std::string resolved_hero = pick_first_valid_png({
                custom_bg,
                meta_dir + "/livearea/contents/bg.png",
                meta_dir + "/pic0.png",
                app_dir + "/sce_sys/livearea/contents/bg.png",
                app_dir + "/sce_sys/pic0.png",
                resolved_icon,
            });

            g.cover_path = !resolved_icon.empty() ? resolved_icon
                : (asset_root + (retail ? "/placeholders/cover_vita_blue.png" : "/placeholders/cover_nes_mint.png"));
            g.hero_path = !resolved_hero.empty() ? resolved_hero
                : (asset_root + (retail ? "/placeholders/hero_vita_blue.png" : "/placeholders/hero_nes_mint.png"));
            lib.games.push_back(std::move(g));
        }
        sceIoDclose(dfd);
    }

    // 2. Scan PSP ISO/CSO files under <adrenaline_partition>pspemu/ISO
    {
        std::string iso_dir = adr_part + "pspemu/ISO";
        SceUID dfd = sceIoDopen(iso_dir.c_str());
        if (dfd >= 0) {
            SceIoDirent ent{};
            while (sceIoDread(dfd, &ent) > 0) {
                std::string name = ent.d_name;
                if (is_excluded_rom_file(name)) continue;
                std::string low = to_lower_str(name);
                if (low.size() < 5) continue;
                bool is_iso = (low.substr(low.size() - 4) == ".iso");
                bool is_cso = (low.substr(low.size() - 4) == ".cso");
                if (!is_iso && !is_cso) continue;

                std::string full_path = iso_dir + "/" + name;
                CleanedRomName cleaned = clean_rom_filename(name);
                ExtractedPspMedia media{};
                std::string cached_ico = psp_cache + "/" + cleaned.stem_no_ext + "_icon0.png";
                std::string cached_pic = psp_cache + "/" + cleaned.stem_no_ext + "_pic1.png";
                if (is_valid_png(cached_ico)) {
                    media.icon0_path = cached_ico;
                    if (is_valid_png(cached_pic)) media.pic1_path = cached_pic;
                } else if (is_iso) {
                    extract_iso_psp_media(full_path, psp_cache, cleaned.stem_no_ext, media);
                }

                std::string tid = !media.sfo.title_id.empty() ? media.sfo.title_id : "PSPEMUCFW";
                std::string title = !media.sfo.title.empty() ? media.sfo.title : cleaned.display_title;
                std::string custom_cov = find_matching_art(
                    {data_root + "/covers/psp", data_root + "/covers",
                     scan_cfg.scan_retroflow_dirs ? "ux0:data/RetroFlow/COVERS/PSP" : ""},
                    cleaned.stem_no_ext, title, tid);
                std::string custom_bg = find_matching_art(
                    {data_root + "/heroes/psp", data_root + "/heroes",
                     scan_cfg.scan_retroflow_dirs ? "ux0:data/RetroFlow/BACKGROUNDS/PSP" : ""},
                    cleaned.stem_no_ext, title, tid);

                GameItem g;
                g.id = "PSP:" + name;
                g.title = title;
                g.subtitle = "PSP (" + adr_part + " Adrenaline)";
                g.description = "PSP image in " + iso_dir + "/";
                g.platform = PlatformKind::Psp;
                g.backend = LaunchBackend::AdrenalineAutorun;
                g.title_id = tid;
                g.rom_path = full_path;
                g.cover_path = !custom_cov.empty() ? custom_cov
                    : (!media.icon0_path.empty() ? media.icon0_path
                                                 : (asset_root + "/placeholders/cover_psp_slate.png"));
                g.hero_path = !custom_bg.empty() ? custom_bg
                    : (!media.pic1_path.empty() ? media.pic1_path
                                                : (asset_root + "/placeholders/hero_psp_slate.png"));
                g.accent_color = Color::from_hex(0x7B8BB2);
                seen_rom_paths.insert(to_lower_str(full_path));
                lib.games.push_back(std::move(g));
            }
            sceIoDclose(dfd);
        }
    }

    // 3. Scan PS1/PSP EBOOT.PBP under <adrenaline_partition>pspemu/PSP/GAME
    {
        std::string game_dir = adr_part + "pspemu/PSP/GAME";
        SceUID dfd = sceIoDopen(game_dir.c_str());
        if (dfd >= 0) {
            SceIoDirent ent{};
            while (sceIoDread(dfd, &ent) > 0) {
                if (ent.d_name[0] == '.') continue;
                std::string folder = ent.d_name;
                if (folder == "BOOT") continue;
                std::string pbp = game_dir + "/" + folder + "/EBOOT.PBP";
                if (!file_exists(pbp)) continue;

                ExtractedPspMedia media{};
                std::string cached_ico = psp_cache + "/pbp_" + folder + "_icon0.png";
                std::string cached_pic = psp_cache + "/pbp_" + folder + "_pic1.png";
                if (is_valid_png(cached_ico)) {
                    parse_pbp_sfo(pbp, media.sfo);
                    media.icon0_path = cached_ico;
                    if (is_valid_png(cached_pic)) media.pic1_path = cached_pic;
                } else {
                    extract_pbp_media(pbp, psp_cache, "pbp_" + folder, media);
                }
                bool is_ps1 = (media.sfo.category == "ME");
                std::string tid = !media.sfo.title_id.empty() ? media.sfo.title_id : "PSPEMUCFW";
                std::string title = !media.sfo.title.empty() ? media.sfo.title : folder;

                std::string rf_cov = is_ps1 ? "ux0:data/RetroFlow/COVERS/PSX" : "ux0:data/RetroFlow/COVERS/PSP";
                std::string custom_cov = find_matching_art(
                    {data_root + (is_ps1 ? "/covers/ps1" : "/covers/psp"), data_root + "/covers",
                     scan_cfg.scan_retroflow_dirs ? rf_cov : ""},
                    folder, title, tid);

                GameItem g;
                g.id = std::string(is_ps1 ? "PS1:" : "PSP:") + folder;
                g.title = title;
                g.subtitle = is_ps1 ? ("PS1 (" + adr_part + " Adrenaline)") : ("PSP EBOOT (" + adr_part + ")");
                g.description = "PBP title in " + game_dir + "/" + folder;
                g.platform = is_ps1 ? PlatformKind::Ps1 : PlatformKind::Psp;
                g.backend = LaunchBackend::AdrenalineAutorun;
                g.title_id = tid;
                g.rom_path = pbp;
                g.cover_path = !custom_cov.empty() ? custom_cov
                    : (!media.icon0_path.empty()
                        ? media.icon0_path
                        : (asset_root + (is_ps1 ? "/placeholders/cover_ps1_amber.png" : "/placeholders/cover_psp_slate.png")));
                g.hero_path = !media.pic1_path.empty()
                    ? media.pic1_path
                    : (asset_root + (is_ps1 ? "/placeholders/hero_ps1_amber.png" : "/placeholders/hero_psp_slate.png"));
                g.accent_color = is_ps1 ? Color::from_hex(0xE68A4C) : Color::from_hex(0x7B8BB2);
                seen_rom_paths.insert(to_lower_str(pbp));
                lib.games.push_back(std::move(g));
            }
            sceIoDclose(dfd);
        }
    }

    // 4. Direct RetroFlow-compatible ROM folder scanning across all supported retro systems
    for (const auto& spec : default_rom_system_specs()) {
        std::vector<std::string> dirs_to_scan;
        auto custom_it = scan_cfg.custom_rom_dirs.find(static_cast<int>(spec.platform));
        if (custom_it != scan_cfg.custom_rom_dirs.end() && !custom_it->second.empty()) {
            dirs_to_scan.push_back(custom_it->second);
        }
        dirs_to_scan.push_back(data_root + "/roms/" + spec.short_key);
        dirs_to_scan.push_back("ux0:roms/" + spec.short_key);
        if (scan_cfg.scan_retroflow_dirs && !spec.retroflow_folder.empty()) {
            dirs_to_scan.push_back("ux0:data/RetroFlow/ROMS/" + spec.retroflow_folder);
        }
        if (!spec.native_extra_dir.empty()) {
            dirs_to_scan.push_back(spec.native_extra_dir);
        }

        std::vector<std::string> cover_dirs = {
            data_root + "/covers/" + spec.short_key,
            data_root + "/covers",
        };
        std::vector<std::string> hero_dirs = {
            data_root + "/heroes/" + spec.short_key,
            data_root + "/heroes",
        };
        if (scan_cfg.scan_retroflow_dirs && !spec.retroflow_folder.empty()) {
            cover_dirs.push_back("ux0:data/RetroFlow/COVERS/" + spec.retroflow_folder);
            hero_dirs.push_back("ux0:data/RetroFlow/BACKGROUNDS/" + spec.retroflow_folder);
        }
        if (!spec.retroflow_folder.empty()) {
            cover_dirs.push_back("ux0:data/retroarch/thumbnails/" + spec.retroflow_folder + "/Named_Boxarts");
            hero_dirs.push_back("ux0:data/retroarch/thumbnails/" + spec.retroflow_folder + "/Named_Snaps");
        }

        for (const auto& dir : dirs_to_scan) {
            auto files = scan_rom_directory(dir, spec.scan_depth, spec.allowed_exts);
            for (const auto& rf : files) {
                std::string norm_key = to_lower_str(rf.full_path);
                if (seen_rom_paths.count(norm_key) > 0) continue;
                seen_rom_paths.insert(norm_key);

                CleanedRomName cleaned = clean_rom_filename(rf.filename);
                std::string title = cleaned.display_title;
                std::string extracted_tid;

                // For PS1 .pbp files inside RetroArch/RetroFlow folders, extract PARAM.SFO title if present
                if (spec.platform == PlatformKind::Ps1 &&
                    to_lower_str(rf.filename).ends_with(".pbp")) {
                    SfoInfo sfo{};
                    if (parse_pbp_sfo(rf.full_path, sfo)) {
                        if (!sfo.title.empty()) title = sfo.title;
                        extracted_tid = sfo.title_id;
                    }
                }

                std::string cov = find_matching_art(cover_dirs, cleaned.stem_no_ext, title, extracted_tid);
                std::string hero = find_matching_art(hero_dirs, cleaned.stem_no_ext, title, extracted_tid);

                GameItem g;
                g.id = "ROM:" + spec.short_key + ":" + cleaned.stem_no_ext;
                g.title = title;
                g.subtitle = std::string(platform_short_name(spec.platform)) +
                             (cleaned.region_tag.empty() ? "" : (" | " + cleaned.region_tag));
                g.description = "ROM in " + dir;
                g.platform = spec.platform;
                g.backend = spec.default_backend;
                g.title_id = spec.default_title_id;
                g.rom_path = rf.full_path;
                g.core_name = spec.default_core;
                g.cover_path = !cov.empty() ? cov
                                            : (asset_root + "/placeholders/cover_" + spec.placeholder_tag + ".png");
                g.hero_path = !hero.empty() ? hero
                                            : (asset_root + "/placeholders/hero_" + spec.placeholder_tag + ".png");
                g.accent_color = spec.accent_color;
                lib.games.push_back(std::move(g));
            }
        }
    }

    // 5. Scan RetroArch .lpl playlists under ux0:data/retroarch/playlists (deduplicated against folder scans)
    if (scan_cfg.scan_retroarch_playlists) {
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
                    if (seen_rom_paths.count(to_lower_str(e.path)) > 0) continue;
                    seen_rom_paths.insert(to_lower_str(e.path));

                    PlatformKind pk = infer_platform_from_db(e.db_name.empty() ? name : e.db_name, e.path);
                    CleanedRomName cleaned = clean_rom_filename(e.label);
                    GameItem g;
                    g.id = "RA:" + e.path;
                    g.title = cleaned.display_title;
                    g.subtitle = std::string(platform_short_name(pk)) + " (RetroArch Playlist)";
                    g.description = "RetroArch playlist entry";
                    g.platform = pk;
                    g.backend = LaunchBackend::RetroArch;
                    g.title_id = "RETROVITA";
                    g.rom_path = e.path;
                    g.core_name = (!e.core_path.empty() && e.core_path != "DETECT")
                        ? e.core_path
                        : default_retroarch_core(pk);
                    const char* tag = (pk == PlatformKind::Gba || pk == PlatformKind::GbGbc) ? "gba_violet"
                                    : (pk == PlatformKind::Snes) ? "snes_coral"
                                    : (pk == PlatformKind::Ps1) ? "ps1_amber"
                                    : (pk == PlatformKind::N64) ? "n64_gold"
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

namespace {

std::string sanitize_tsv_field(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\t' || c == '\r' || c == '\n') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

std::vector<std::string> split_tsv_line(const std::string& line) {
    std::vector<std::string> cols;
    size_t start = 0;
    while (true) {
        size_t pos = line.find('\t', start);
        if (pos == std::string::npos) {
            cols.push_back(line.substr(start));
            break;
        }
        cols.push_back(line.substr(start, pos - start));
        start = pos + 1;
    }
    return cols;
}

uint32_t color_to_rgb_hex(Color c) {
    uint32_t r = static_cast<uint32_t>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t g = static_cast<uint32_t>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f + 0.5f);
    uint32_t b = static_cast<uint32_t>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f + 0.5f);
    return (r << 16) | (g << 8) | b;
}

}  // namespace

bool save_library_cache(const std::string& data_root, const LibraryData& lib) {
    if (lib.using_mock_data || lib.games.empty()) return false;
    std::error_code ec;
    fs::create_directories(data_root, ec);

    const std::string final_path = data_root + "/library_cache.tsv";
    const std::string tmp_path = final_path + ".tmp";

    std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;

    ofs << "COCOON_LIB_CACHE_V1\n";
    for (const auto& g : lib.games) {
        if (g.is_folder) continue;
        ofs << sanitize_tsv_field(g.id) << '\t'
            << sanitize_tsv_field(g.title) << '\t'
            << sanitize_tsv_field(g.subtitle) << '\t'
            << sanitize_tsv_field(g.description) << '\t'
            << static_cast<int>(g.platform) << '\t'
            << static_cast<int>(g.backend) << '\t'
            << sanitize_tsv_field(g.title_id) << '\t'
            << sanitize_tsv_field(g.rom_path) << '\t'
            << sanitize_tsv_field(g.core_name) << '\t'
            << sanitize_tsv_field(g.cover_path) << '\t'
            << sanitize_tsv_field(g.hero_path) << '\t'
            << color_to_rgb_hex(g.accent_color) << '\n';
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();

    fs::rename(tmp_path, final_path, ec);
    if (ec) {
        fs::remove(final_path, ec);
        ec.clear();
        fs::rename(tmp_path, final_path, ec);
    }
    return !ec;
}

bool load_library_cache(const std::string& data_root, const std::string& asset_root, LibraryData& out_lib) {
    const std::string path = data_root + "/library_cache.tsv";
    std::ifstream ifs(path);
    if (!ifs) return false;

    std::string header;
    if (!std::getline(ifs, header)) return false;
    if (!header.empty() && header.back() == '\r') header.pop_back();
    if (header != "COCOON_LIB_CACHE_V1") return false;

    LibraryData lib;
    lib.using_mock_data = false;

    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        auto cols = split_tsv_line(line);
        if (cols.size() < 12) continue;

        GameItem g;
        g.id = cols[0];
        g.title = cols[1];
        g.subtitle = cols[2];
        g.description = cols[3];
        try {
            int pk = std::stoi(cols[4]);
            int bk = std::stoi(cols[5]);
            uint32_t hex = static_cast<uint32_t>(std::stoul(cols[11]));
            g.platform = static_cast<PlatformKind>(pk);
            g.backend = static_cast<LaunchBackend>(bk);
            g.accent_color = Color::from_hex(hex);
        } catch (...) {
            continue;
        }
        g.title_id = cols[6];
        g.rom_path = cols[7];
        g.core_name = cols[8];
        g.cover_path = cols[9];
        g.hero_path = cols[10];
        lib.games.push_back(std::move(g));
    }

    if (lib.games.empty()) return false;
    rebuild_smart_folders(lib, asset_root);
    out_lib = std::move(lib);
    return true;
}

}  // namespace cocoon
