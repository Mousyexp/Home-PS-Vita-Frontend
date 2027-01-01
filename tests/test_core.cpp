#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

#include "core/config.hpp"
#include "data/adrenaline_boot.hpp"
#include "data/custom_folders.hpp"
#include "data/player_overrides.hpp"
#include "data/presets.hpp"
#include "data/psp_media.hpp"
#include "data/rom_scanner.hpp"
#include "data/sfo_parser.hpp"
#include "data/state_store.hpp"
#include "data/user_meta.hpp"
#include "net/scraper.hpp"
#include "net/silk_pod.hpp"
#include "platform/return_plugins.hpp"
#include "theme/theme_loader.hpp"

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

using namespace cocoon;

static std::vector<uint8_t> make_fake_sfo(const std::string& title, const std::string& tid,
                                          const std::string& cat = "GD") {
    std::vector<uint8_t> keys;
    auto push_str = [&](std::vector<uint8_t>& buf, const std::string& s) -> uint32_t {
        uint32_t off = static_cast<uint32_t>(buf.size());
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(0);
        return off;
    };
    uint32_t k_title = push_str(keys, "TITLE");
    uint32_t k_tid = push_str(keys, "TITLE_ID");
    uint32_t k_cat = push_str(keys, "CATEGORY");
    while (keys.size() % 4 != 0) keys.push_back(0);

    std::vector<uint8_t> vals;
    uint32_t v_title = push_str(vals, title);
    uint32_t v_tid = push_str(vals, tid);
    uint32_t v_cat = push_str(vals, cat);

    uint32_t key_table_off = 20 + 3 * 16;
    uint32_t data_table_off = key_table_off + static_cast<uint32_t>(keys.size());

    std::vector<uint8_t> out(data_table_off + vals.size(), 0);
    auto wr16 = [&](size_t pos, uint16_t v) {
        out[pos] = static_cast<uint8_t>(v & 0xFF);
        out[pos + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    };
    auto wr32 = [&](size_t pos, uint32_t v) {
        out[pos] = static_cast<uint8_t>(v & 0xFF);
        out[pos + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        out[pos + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        out[pos + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };

    out[0] = 0x00; out[1] = 'P'; out[2] = 'S'; out[3] = 'F';
    wr32(4, 0x00000101);
    wr32(8, key_table_off);
    wr32(12, data_table_off);
    wr32(16, 3);

    auto write_ent = [&](size_t idx, uint32_t ko, uint32_t len, uint32_t vo) {
        size_t p = 20 + idx * 16;
        wr16(p + 0, static_cast<uint16_t>(ko));
        wr16(p + 2, 0x0204);
        wr32(p + 4, len);
        wr32(p + 8, len);
        wr32(p + 12, vo);
    };
    write_ent(0, k_title, static_cast<uint32_t>(title.size() + 1), v_title);
    write_ent(1, k_tid, static_cast<uint32_t>(tid.size() + 1), v_tid);
    write_ent(2, k_cat, static_cast<uint32_t>(cat.size() + 1), v_cat);

    std::memcpy(out.data() + key_table_off, keys.data(), keys.size());
    std::memcpy(out.data() + data_table_off, vals.data(), vals.size());
    return out;
}

static void write_synthetic_pbp(const std::string& path,
                                const std::vector<uint8_t>& sfo,
                                const std::vector<uint8_t>& icon_png) {
    uint8_t hdr[40]{};
    hdr[0] = 0x00; hdr[1] = 'P'; hdr[2] = 'B'; hdr[3] = 'P';
    uint32_t off0 = 40;
    uint32_t off1 = off0 + static_cast<uint32_t>(sfo.size());
    uint32_t off2 = off1 + static_cast<uint32_t>(icon_png.size());
    auto wr32 = [&](size_t p, uint32_t v) {
        hdr[p] = static_cast<uint8_t>(v & 0xFF);
        hdr[p + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        hdr[p + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        hdr[p + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };
    wr32(8, off0);
    wr32(12, off1);
    for (int i = 2; i < 8; ++i) wr32(8 + i * 4, off2);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    ofs.write(reinterpret_cast<const char*>(sfo.data()), static_cast<std::streamsize>(sfo.size()));
    ofs.write(reinterpret_cast<const char*>(icon_png.data()), static_cast<std::streamsize>(icon_png.size()));
}

static void write_synthetic_psp_iso(const std::string& path,
                                    const std::vector<uint8_t>& sfo,
                                    const std::vector<uint8_t>& icon_png) {
    // Minimal ISO-9660 with 22 sectors (45 KiB):
    // Sector 16: PVD -> root dir at sector 17
    // Sector 17: root dir containing PSP_GAME -> sector 18
    // Sector 18: PSP_GAME dir containing PARAM.SFO (sector 19) & ICON0.PNG (sector 20)
    std::vector<uint8_t> iso(22 * 2048, 0);
    auto wr32 = [&](size_t p, uint32_t v) {
        iso[p] = static_cast<uint8_t>(v & 0xFF);
        iso[p + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
        iso[p + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
        iso[p + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    };
    auto add_dir_rec = [&](size_t& pos, const std::string& name, uint32_t lba, uint32_t sz, bool is_dir) {
        uint8_t rec_len = static_cast<uint8_t>(33 + name.size() + ((name.size() % 2 == 0) ? 1 : 0));
        iso[pos] = rec_len;
        wr32(pos + 2, lba);
        wr32(pos + 10, sz);
        iso[pos + 25] = is_dir ? 0x02 : 0x00;
        iso[pos + 32] = static_cast<uint8_t>(name.size());
        std::memcpy(&iso[pos + 33], name.data(), name.size());
        pos += rec_len;
    };

    // PVD at sector 16
    size_t pvd = 16 * 2048;
    iso[pvd + 0] = 1;
    std::memcpy(&iso[pvd + 1], "CD001", 5);
    wr32(pvd + 156 + 2, 17);
    wr32(pvd + 156 + 10, 2048);

    size_t root = 17 * 2048;
    add_dir_rec(root, "PSP_GAME", 18, 2048, true);

    size_t pg = 18 * 2048;
    add_dir_rec(pg, "PARAM.SFO;1", 19, static_cast<uint32_t>(sfo.size()), false);
    add_dir_rec(pg, "ICON0.PNG;1", 20, static_cast<uint32_t>(icon_png.size()), false);

    std::memcpy(&iso[19 * 2048], sfo.data(), sfo.size());
    std::memcpy(&iso[20 * 2048], icon_png.data(), icon_png.size());

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    ofs.write(reinterpret_cast<const char*>(iso.data()), static_cast<std::streamsize>(iso.size()));
}

int main() {
    // 1. Single display-name config check
    CHECK(std::strlen(config::kDisplayName) > 0);
    CHECK(std::strlen(config::kTitleId) == 9);

    // 2. SFO binary parser test
    auto sfo_bytes = make_fake_sfo("Gravity\nDrift", "PCSA00011");
    SfoInfo info{};
    CHECK(parse_sfo_buffer(sfo_bytes.data(), sfo_bytes.size(), info));
    CHECK(info.title == "Gravity Drift");
    CHECK(info.title_id == "PCSA00011");

    // 3. RetroArch JSON + legacy .lpl parser tests
    const std::string json_lpl = R"({
      "version": "1.5",
      "items": [
        { "path": "ux0:roms/gba/Metroid.gba", "label": "Metroid Orbit", "core_path": "gpsp_libretro", "db_name": "Nintendo - Game Boy Advance.lpl" }
      ]
    })";
    auto entries = parse_retroarch_playlist(json_lpl);
    CHECK(entries.size() == 1);
    CHECK(entries[0].label == "Metroid Orbit");
    CHECK(entries[0].core_path == "gpsp_libretro");

    const std::string legacy_lpl =
        "ux0:roms/snes/Chrono.sfc\nChrono Epoch\nDETECT\nDETECT\n00000000|crc\nNintendo - Super Nintendo Entertainment System.lpl\n";
    auto leg = parse_retroarch_playlist(legacy_lpl);
    CHECK(leg.size() == 1);
    CHECK(leg[0].label == "Chrono Epoch");

    // 4. Launch URI builders
    CHECK(build_vita_app_uri("PCSA00011") == "psgm:play?titleid=PCSA00011");
    CHECK(build_retroarch_uri("gpsp_libretro", "ux0:roms/gba/Game.gba") ==
          "psgm:play?titleid=RETROVITA&param=app0:/gpsp_libretro.self&param2=ux0:roms/gba/Game.gba");
    CHECK(build_emu4vita_uri("gpsp", "ux0:roms/gba/A & B.gba") ==
          "psgm:play?titleid=EMU4VPLUS&core=gpsp&rom=ux0:roms/gba/A%20%26%20B.gba");

    // 5. Return-plugin mutual exclusion guard & RTL theme generator
    CHECK(detect_return_plugin_from_tai_config("*main\nur0:tai/VitaAutoLauncher.suprx\n") ==
          ReturnPluginStatus::VitaAutoLauncher);
    CHECK(detect_return_plugin_from_tai_config("*main\nur0:tai/return-to-launcher.suprx\n") ==
          ReturnPluginStatus::ReturnToLauncher);
    CHECK(detect_return_plugin_from_tai_config(
              "*KERNEL\nur0:tai/ValCover.skprx\n*main\nur0:tai/VitaAutoLauncher.suprx\nur0:tai/return-to-launcher.suprx\n") ==
          ReturnPluginStatus::ConflictBothInstalled);
    CHECK(detect_return_plugin_from_tai_config("# ur0:tai/VitaAutoLauncher.suprx\n*main\n") ==
          ReturnPluginStatus::None);

    auto played = parse_val_played_log("PCSA00011 420\nINVALID 10\nPCSE00120 1800\n");
    CHECK(played.size() == 2);
    CHECK(played[0].first == "PCSA00011" && played[0].second == 420);
    CHECK(played[1].first == "PCSE00120" && played[1].second == 1800);

    std::string rtl_ini = build_rtl_theme_ini("Cocoon", 2, Color::from_hex(0x121829),
                                              Color::from_hex(0x4F8EF7), Color::from_hex(0xFFFFFF));
    CHECK(rtl_ini.find("name=Cocoon") != std::string::npos);
    CHECK(rtl_ini.find("bg_color=#121829") != std::string::npos);
    CHECK(rtl_ini.find("accent_color=#4F8EF7") != std::string::npos);

    // 6. Atomic state save & restore across launches
    std::string tmp_dir = "/tmp/cocoon_vita_test_state";
    std::filesystem::remove_all(tmp_dir);
    LauncherSettings s_out{};
    s_out.theme_mode = ThemeMode::Oled;
    s_out.surface_material = SurfaceMaterial::Solid;
    s_out.grid_rows = 1;
    s_out.one_row_style = OneRowStyle::CoverFlow;
    s_out.dock_on_top = true;

    SavedSessionState st_out{};
    st_out.active_folder_id = "smart_psvita";
    st_out.selected_item_id = "PCSE00120";
    st_out.selected_index = 2;
    st_out.docket_expanded = true;
    st_out.last_launched_id = "PCSE00120";
    st_out.last_launched_title = "Midnight Persona";

    CHECK(save_settings_and_state(tmp_dir, s_out, st_out));

    LauncherSettings s_in{};
    SavedSessionState st_in{};
    CHECK(load_settings_and_state(tmp_dir, s_in, st_in));
    CHECK(s_in.theme_mode == ThemeMode::Oled);
    CHECK(s_in.surface_material == SurfaceMaterial::Solid);
    CHECK(s_in.grid_rows == 1);
    CHECK(s_in.one_row_style == OneRowStyle::CoverFlow);
    CHECK(s_in.dock_on_top == true);
    CHECK(st_in.active_folder_id == "smart_psvita");
    CHECK(st_in.selected_item_id == "PCSE00120");
    CHECK(st_in.selected_index == 2);
    CHECK(st_in.docket_expanded == true);
    CHECK(st_in.last_launched_title == "Midnight Persona");

    // 7. Synthetic PSP ISO-9660 + PS1 EBOOT.PBP embedded PARAM.SFO & ICON0.PNG extraction
    std::vector<uint8_t> fake_png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x01, 0x02};
    auto psp_sfo = make_fake_sfo("Valkyria Tactics", "ULUS10566", "UG");
    auto ps1_sfo = make_fake_sfo("Symphony Castle", "SLUS00594", "ME");

    std::string iso_path = tmp_dir + "/test_psp.iso";
    std::string pbp_path = tmp_dir + "/EBOOT.PBP";
    std::string cache_dir = tmp_dir + "/psp_cache";
    write_synthetic_psp_iso(iso_path, psp_sfo, fake_png);
    write_synthetic_pbp(pbp_path, ps1_sfo, fake_png);

    ExtractedPspMedia iso_med{};
    CHECK(extract_iso_psp_media(iso_path, cache_dir, "valkyria", iso_med));
    CHECK(iso_med.sfo.title == "Valkyria Tactics");
    CHECK(iso_med.sfo.title_id == "ULUS10566");
    CHECK(std::filesystem::exists(iso_med.icon0_path));

    ExtractedPspMedia pbp_med{};
    CHECK(extract_pbp_media(pbp_path, cache_dir, "symphony", pbp_med));
    CHECK(pbp_med.sfo.title == "Symphony Castle");
    CHECK(pbp_med.sfo.category == "ME");
    CHECK(std::filesystem::exists(pbp_med.icon0_path));

    // 8. Cocoon theme.json parser & palette override
    const std::string sample_theme_json = R"({
      "name": "Midnight Sakura",
      "author": "TestAuthor",
      "version": "1.2.0",
      "theme_mode": "OLED",
      "color_scheme": {
        "background_gradient_start": "#100818",
        "accent_gradient_start": "#FF66AA",
        "text_primary": "#FFF0F5"
      },
      "settings": {
        "surface_material": "SOLID",
        "dock_on_top": true
      }
    })";
    CustomThemeDef tdef{};
    CHECK(parse_cocoon_theme_json(sample_theme_json, tmp_dir, "midnight-sakura", tdef));
    CHECK(tdef.name == "Midnight Sakura");
    CHECK(tdef.theme_mode.has_value() && *tdef.theme_mode == ThemeMode::Oled);
    CHECK(tdef.surface_material.has_value() && *tdef.surface_material == SurfaceMaterial::Solid);
    CHECK(tdef.dock_on_top.has_value() && *tdef.dock_on_top == true);
    ThemePalette pal = resolve_palette(ThemeMode::Dark, 0);
    apply_custom_theme_palette(tdef, pal);
    CHECK(std::abs(pal.accent_start.r - 1.0f) < 0.01f);

    // 9. Home Presets round-trip persistence
    auto presets = default_home_presets();
    presets.push_back(capture_preset_from_settings("My Vita Preset", s_out));
    CHECK(save_home_presets(tmp_dir, presets));
    auto loaded_presets = load_home_presets(tmp_dir);
    CHECK(loaded_presets.size() == presets.size());
    CHECK(loaded_presets.back().name == "My Vita Preset");
    CHECK(loaded_presets.back().one_row_style == OneRowStyle::CoverFlow);

    // 10. Per-game player overrides persistence & application
    auto ps1_choices = available_players_for_platform(PlatformKind::Ps1);
    CHECK(ps1_choices.size() >= 3);
    PlayerOverrideMap pom;
    pom["ps1_symphony"] = PlayerOverride{LaunchBackend::Emu4VitaPlus, "pcsx_rearmed"};
    pom["gba_metroid"] = PlayerOverride{LaunchBackend::RetroArch, "mgba_libretro"};
    CHECK(save_player_overrides(tmp_dir, pom));
    auto loaded_pom = load_player_overrides(tmp_dir);
    CHECK(loaded_pom.size() == 2);
    CHECK(loaded_pom["ps1_symphony"].backend == LaunchBackend::Emu4VitaPlus);
    CHECK(loaded_pom["ps1_symphony"].core_name == "pcsx_rearmed");
    CHECK(loaded_pom["gba_metroid"].core_name == "mgba_libretro");

    LibraryData test_lib;
    GameItem g_ps1;
    g_ps1.id = "ps1_symphony";
    g_ps1.title = "Symphony Castle";
    g_ps1.platform = PlatformKind::Ps1;
    g_ps1.backend = LaunchBackend::AdrenalineAutorun;
    g_ps1.title_id = "PSPEMUCFW";
    g_ps1.playtime_seconds = 1200;
    GameItem g_gba;
    g_gba.id = "gba_metroid";
    g_gba.title = "Metroid Orbit";
    g_gba.platform = PlatformKind::Gba;
    g_gba.backend = LaunchBackend::RetroArch;
    g_gba.core_name = "gpsp_libretro";
    g_gba.playtime_seconds = 4800;
    GameItem g_vita;
    g_vita.id = "PCSA00011";
    g_vita.title = "Alpha Drift";
    g_vita.platform = PlatformKind::PsVita;
    g_vita.backend = LaunchBackend::VitaApp;
    g_vita.playtime_seconds = 300;
    test_lib.games = {g_ps1, g_gba, g_vita};
    test_lib.home_items = test_lib.games;
    apply_player_overrides(test_lib, loaded_pom);
    CHECK(test_lib.games[0].backend == LaunchBackend::Emu4VitaPlus);
    CHECK(test_lib.games[0].title_id == "EMU4VPLUS");
    CHECK(test_lib.games[1].core_name == "mgba_libretro");
    CHECK(test_lib.home_items[0].backend == LaunchBackend::Emu4VitaPlus);

    // 11. Custom manual folders round-trip (smart folders ignored on save)
    std::vector<FolderItem> cfolders;
    FolderItem smart_f;
    smart_f.id = "smart_psvita";
    smart_f.name = "PS Vita";
    smart_f.smart = true;
    FolderItem manual_f;
    manual_f.id = "custom_rpgs";
    manual_f.name = "Weekend RPGs";
    manual_f.smart = false;
    manual_f.badge_color = Color::from_hex(0xE68A4C);
    manual_f.item_ids = {"ps1_symphony", "gba_metroid"};
    cfolders.push_back(smart_f);
    cfolders.push_back(manual_f);
    CHECK(save_custom_folders(tmp_dir, cfolders));
    auto loaded_cf = load_custom_folders(tmp_dir);
    CHECK(loaded_cf.size() == 1);
    CHECK(loaded_cf[0].id == "custom_rpgs");
    CHECK(loaded_cf[0].name == "Weekend RPGs");
    CHECK(loaded_cf[0].item_ids.size() == 2);
    CHECK(loaded_cf[0].item_ids[1] == "gba_metroid");

    // 12. Library sorting (folders pinned first) & search filtering
    GameItem folder_tile;
    folder_tile.id = "custom_rpgs";
    folder_tile.title = "Zzz Folder";
    folder_tile.is_folder = true;
    std::vector<GameItem> sortable = {g_ps1, g_gba, g_vita, folder_tile};
    sort_game_items(sortable, LibrarySortMode::TitleAZ);
    CHECK(sortable[0].is_folder);
    CHECK(sortable[1].title == "Alpha Drift");
    CHECK(sortable[2].title == "Metroid Orbit");
    CHECK(sortable[3].title == "Symphony Castle");

    sort_game_items(sortable, LibrarySortMode::MostPlayed);
    CHECK(sortable[0].is_folder);
    CHECK(sortable[1].id == "gba_metroid");
    CHECK(sortable[2].id == "ps1_symphony");

    sort_game_items(sortable, LibrarySortMode::Platform);
    CHECK(sortable[0].is_folder);
    CHECK(sortable[1].platform == PlatformKind::PsVita);
    CHECK(sortable[2].platform == PlatformKind::Ps1);
    CHECK(sortable[3].platform == PlatformKind::Gba);

    auto f_all = filter_game_items(test_lib.games, "orbit", -1);
    CHECK(f_all.size() == 1 && f_all[0]->id == "gba_metroid");
    auto f_ps1 = filter_game_items(test_lib.games, "", static_cast<int>(PlatformKind::Ps1));
    CHECK(f_ps1.size() == 1 && f_ps1[0]->id == "ps1_symphony");
    auto f_none = filter_game_items(test_lib.games, "orbit", static_cast<int>(PlatformKind::Ps1));
    CHECK(f_none.empty());

    // 13. RetroFlow-grade No-Intro ROM filename cleaning & exclusion filtering
    auto c1 = clean_rom_filename("Metroid Fusion (USA) (Rev 1) [!].gba");
    CHECK(c1.stem_no_ext == "Metroid Fusion (USA) (Rev 1) [!]");
    CHECK(c1.display_title == "Metroid Fusion");
    CHECK(c1.region_tag == "USA, Rev 1");

    auto c2 = clean_rom_filename("celeste_classic.p8.png");
    CHECK(c2.stem_no_ext == "celeste_classic");
    CHECK(c2.display_title == "celeste_classic");

    CHECK(is_excluded_rom_file(".DS_Store"));
    CHECK(is_excluded_rom_file("._Metroid.gba"));
    CHECK(is_excluded_rom_file("Thumbs.db"));
    CHECK(is_excluded_rom_file("Metroid.sav"));
    CHECK(is_excluded_rom_file("Chrono.srm"));
    CHECK(is_excluded_rom_file("gba_bios.bin"));
    CHECK(is_excluded_rom_file("cover.png"));
    CHECK(!is_excluded_rom_file("bioship.zip"));       // Bio-Ship Paladin exception
    CHECK(!is_excluded_rom_file("celeste.p8.png"));    // PICO-8 cart exception
    CHECK(!is_excluded_rom_file("Metroid (USA).gba"));

    // 14. Recursive ROM directory scan (.bin/.cue dedupe), art auto-matching & rom_dirs.ini persistence
    std::string roms_dir = tmp_dir + "/roms_ps1";
    std::filesystem::create_directories(roms_dir + "/FF7");
    std::ofstream(roms_dir + "/FF7/Final Fantasy VII (USA).cue") << "FILE";
    std::ofstream(roms_dir + "/FF7/Final Fantasy VII (USA).bin") << "BIN";
    std::ofstream(roms_dir + "/FF7/Final Fantasy VII (USA).mcr") << "SAVE";
    std::ofstream(roms_dir + "/scph1001_bios.bin") << "BIOS";
    std::ofstream(roms_dir + "/Symphony (USA).chd") << "CHD";

    auto scanned = scan_rom_directory(roms_dir, 1, {".chd", ".cue", ".bin"});
    CHECK(scanned.size() == 2);  // .cue + .chd only (.bin skipped due to .cue, .mcr & bios excluded)
    CHECK(scanned[0].filename == "Final Fantasy VII (USA).cue");
    CHECK(scanned[0].in_subfolder == true);
    CHECK(scanned[1].filename == "Symphony (USA).chd");

    std::string art_dir = tmp_dir + "/rf_covers";
    std::filesystem::create_directories(art_dir);
    std::ofstream(art_dir + "/Final Fantasy VII.png") << "PNG";
    std::string matched_art = find_matching_art({art_dir}, "Final Fantasy VII (USA)", "Final Fantasy VII", "");
    CHECK(matched_art == art_dir + "/Final Fantasy VII.png");

    RomScanConfig rcfg;
    rcfg.adrenaline_partition = "uma0:";
    rcfg.scan_retroflow_dirs = false;
    rcfg.scan_retroarch_playlists = true;
    rcfg.custom_rom_dirs[static_cast<int>(PlatformKind::Gba)] = "uma0:roms/gba";
    CHECK(save_rom_scan_config(tmp_dir, rcfg));
    auto loaded_rcfg = load_rom_scan_config(tmp_dir);
    CHECK(loaded_rcfg.adrenaline_partition == "uma0:");
    CHECK(loaded_rcfg.scan_retroflow_dirs == false);
    CHECK(loaded_rcfg.scan_retroarch_playlists == true);
    CHECK(loaded_rcfg.custom_rom_dirs[static_cast<int>(PlatformKind::Gba)] == "uma0:roms/gba");

    // 15. Standalone Vita emulator URIs (DaedalusX64/Flycast/DSVita/FAKE-08) & Emu4Vita++ No-Intro encoding
    CHECK(build_standalone_emu_uri(LaunchBackend::DaedalusX64, "ux0:roms/n64/Zelda.z64") ==
          "psgm:play?titleid=DEDALOX64&param=ux0:roms/n64/Zelda.z64");
    CHECK(build_standalone_emu_uri(LaunchBackend::Flycast, "ux0:roms/dc/Crazy.cdi") ==
          "psgm:play?titleid=FLYCASTDC&param=ux0:roms/dc/Crazy.cdi");
    CHECK(build_standalone_emu_uri(LaunchBackend::DSVita, "ux0:data/dsvita/Mario.nds") ==
          "psgm:play?titleid=DSVITA000&param=ux0:data/dsvita/Mario.nds");
    CHECK(build_standalone_emu_uri(LaunchBackend::Fake08, "ux0:data/fake08/celeste.p8.png") ==
          "psgm:play?titleid=FAKE00008&param=ux0:data/fake08/celeste.p8.png");
    CHECK(build_emu4vita_uri("eboot_chimerasnes", "ux0:roms/snes/Chrono (USA).sfc") ==
          "psgm:play?titleid=EMU4VPLUS&core=chimerasnes&rom=ux0:roms/snes/Chrono%20%28USA%29.sfc");

    auto snes_choices = available_players_for_platform(PlatformKind::Snes);
    CHECK(snes_choices.size() >= 3);
    CHECK(std::any_of(snes_choices.begin(),snes_choices.end(),[](auto& c){return c.core_name=="chimerasnes";}));
#ifdef HOME_CONSOLES
    for(auto platform:{PlatformKind::Nes,PlatformKind::Snes,PlatformKind::Genesis}){
        auto options=available_players_for_platform(platform);
        CHECK(options.size()>=2 && options.front().backend==LaunchBackend::EmbeddedConsole);
        CHECK(std::any_of(options.begin(),options.end(),[](auto& c){return c.backend==LaunchBackend::RetroArch;}));
    }
#endif
    auto n64_choices = available_players_for_platform(PlatformKind::N64);
    CHECK(n64_choices.size() >= 2 && n64_choices[0].backend == LaunchBackend::DaedalusX64);

    // 16. Adrenaline Bubble Booter 320-byte boot.bin writer (Adrenaline v7 / Isage v8 BBD1)
    CHECK(normalize_adrenaline_path("UX0:/pspemu/ISO/CrisisCore.ISO") == "ux0:pspemu/iso/crisiscore.iso");
    CHECK(normalize_adrenaline_path("uma0:pspemu/PSP/GAME/SLUS00594/EBOOT.PBP") ==
          "uma0:pspemu/psp/game/slus00594/eboot.pbp");

    AdrenalineBootConfig ab;
    ab.rom_path = "UX0:/pspemu/ISO/RidgeRacer.ISO";
    ab.driver = AdrenalineDriver::Inferno;
    ab.bin_type = AdrenalineBootBinType::EbootOld;
    ab.cpu_speed = 6;
    ab.plugins = 2;
    auto bin = build_adrenaline_boot_bin(ab);
    CHECK(bin.size() == 320);
    CHECK(bin[0x04] == 1 && bin[0x05] == 0);   // INFERNO (LE32)
    CHECK(bin[0x08] == 1 && bin[0x09] == 0);   // EBOOT.OLD (LE32)
    CHECK(bin[0x1C] == 6);                     // cpu_speed
    CHECK(bin[0x20] == 2);                     // plugins
    CHECK(std::memcmp(&bin[0x2C], "BBD1", 4) == 0);
    CHECK(std::string(reinterpret_cast<const char*>(&bin[0x40])) == "ux0:pspemu/iso/ridgeracer.iso");

    std::string adr_dir = tmp_dir + "/retrolncr_data";
    std::filesystem::create_directories(adr_dir);
    std::ofstream(adr_dir + "/boot.inf") << "STALE";
    std::ofstream(adr_dir + "/config.bin") << "STALE";
    CHECK(write_adrenaline_boot_bin(adr_dir, ab));
    CHECK(std::filesystem::exists(adr_dir + "/boot.bin"));
    CHECK(std::filesystem::file_size(adr_dir + "/boot.bin") == 320);
    CHECK(!std::filesystem::exists(adr_dir + "/boot.inf"));
    CHECK(!std::filesystem::exists(adr_dir + "/config.bin"));

    // 17. Nintendo 3DS (Azahar) URI, ROM scanner spec, and Player Picker
    CHECK(build_standalone_emu_uri(LaunchBackend::Azahar, "ux0:data/azahar/roms/Zelda.3ds") ==
          "psgm:play?titleid=AZAHARPSV&param=ux0:data/azahar/roms/Zelda.3ds");
    bool found_3ds_spec = false;
    for (const auto& sp : default_rom_system_specs()) {
        if (sp.platform == PlatformKind::N3ds) {
            found_3ds_spec = true;
            CHECK(sp.default_backend == LaunchBackend::Azahar);
            CHECK(sp.short_key == "3ds");
            CHECK(sp.retroflow_folder == "Nintendo - Nintendo 3DS");
        }
    }
    CHECK(found_3ds_spec);
    auto n3ds_choices = available_players_for_platform(PlatformKind::N3ds);
    CHECK(!n3ds_choices.empty() && n3ds_choices[0].backend == LaunchBackend::Azahar);

    // 18. Atomic user_meta.ini persistence (favorites, playtime, recents, and Edit Grid home_order)
    UserLibraryMeta um;
    um.favorited_ids.insert("game_b");
    um.unfavorited_ids.insert("game_a");
    um.playtime_seconds["game_b"] = 7200;
    um.last_played_epoch["game_b"] = 1767123456;
    um.home_order = {"game_c", "game_b", "game_a"};
    CHECK(save_user_meta(tmp_dir, um));
    auto um_loaded = load_user_meta(tmp_dir);
    CHECK(um_loaded.favorited_ids.count("game_b") == 1);
    CHECK(um_loaded.unfavorited_ids.count("game_a") == 1);
    CHECK(um_loaded.playtime_seconds["game_b"] == 7200);
    CHECK(um_loaded.last_played_epoch["game_b"] == 1767123456);
    CHECK(um_loaded.home_order.size() == 3 && um_loaded.home_order[0] == "game_c");

    LibraryData ulib;
    GameItem ga; ga.id = "game_a"; ga.favorite = true; ga.playtime_seconds = 100;
    GameItem gb; gb.id = "game_b"; gb.favorite = false; gb.playtime_seconds = 50;
    GameItem gc; gc.id = "game_c"; gc.favorite = false; gc.playtime_seconds = 0;
    GameItem gd; gd.id = "game_d"; gd.favorite = false; gd.playtime_seconds = 0;
    ulib.games = {ga, gb, gc, gd};
    ulib.home_items = {ga, gb, gc, gd};
    apply_user_meta_to_library(ulib, um_loaded);
    CHECK(ulib.find_game("game_a")->favorite == false);
    CHECK(ulib.find_game("game_b")->favorite == true);
    CHECK(ulib.find_game("game_b")->playtime_seconds == 7200);
    CHECK(ulib.home_items[0].id == "game_c");
    CHECK(ulib.home_items[1].id == "game_b");
    CHECK(ulib.home_items[2].id == "game_a");
    CHECK(ulib.home_items[3].id == "game_d");  // newly discovered item preserved at end

    // 19. Per-game Adrenaline Bubble Booter driver/CPU/high-memory overrides in players.ini
    PlayerOverrideMap amap;
    PlayerOverride aov;
    aov.backend = LaunchBackend::AdrenalineAutorun;
    aov.adrenaline_driver = 1;    // Inferno
    aov.adrenaline_cpu = 6;       // 333/166 MHz
    aov.adrenaline_high_mem = 1;  // Enable
    amap["psp_iso_01"] = aov;
    CHECK(save_player_overrides(tmp_dir, amap));
    auto amap_loaded = load_player_overrides(tmp_dir);
    CHECK(amap_loaded.count("psp_iso_01") == 1);
    CHECK(amap_loaded["psp_iso_01"].adrenaline_driver == 1);
    CHECK(amap_loaded["psp_iso_01"].adrenaline_cpu == 6);
    CHECK(amap_loaded["psp_iso_01"].adrenaline_high_mem == 1);
    CHECK(std::string(adrenaline_driver_name(1)) == "Inferno");
    CHECK(std::string(adrenaline_cpu_name(6)) == "333/166 MHz");
    CHECK(std::string(adrenaline_high_mem_name(1)) == "Enable");

    LibraryData plib;
    GameItem psp_g;
    psp_g.id = "psp_iso_01";
    psp_g.platform = PlatformKind::Psp;
    plib.games = {psp_g};
    plib.home_items = {psp_g};
    apply_player_overrides(plib, amap_loaded);
    CHECK(plib.games[0].adrenaline_driver == 1);
    CHECK(plib.games[0].adrenaline_cpu == 6);
    CHECK(plib.games[0].adrenaline_high_mem == 1);

    // 20. Atomic library_cache.tsv save/load round-trip (instant second boot on PS Vita)
    {
        LibraryData src_lib;
        src_lib.using_mock_data = false;
        GameItem v1;
        v1.id = "PCSE00120";
        v1.title = "Persona 4 Golden";
        v1.subtitle = "PS Vita v1.00";
        v1.description = "Installed PS Vita title (PCSE00120)";
        v1.platform = PlatformKind::PsVita;
        v1.backend = LaunchBackend::VitaApp;
        v1.title_id = "PCSE00120";
        v1.cover_path = "ur0:appmeta/PCSE00120/icon0.png";
        v1.hero_path = "ur0:appmeta/PCSE00120/livearea/contents/bg.png";
        v1.accent_color = Color::from_hex(0x4F8EF7);

        GameItem g2;
        g2.id = "ROM:gba:Advance Wars";
        g2.title = "Advance Wars";
        g2.subtitle = "GBA | USA";
        g2.description = "ROM in ux0:roms/gba";
        g2.platform = PlatformKind::Gba;
        g2.backend = LaunchBackend::RetroArch;
        g2.title_id = "RETROVITA";
        g2.rom_path = "ux0:roms/gba/Advance Wars (USA).gba";
        g2.core_name = "gpsp_libretro";
        g2.cover_path = "ux0:data/RetroFlow/COVERS/GBA/Advance Wars.png";
        g2.hero_path = "app0:assets/placeholders/hero_gba_violet.png";
        g2.accent_color = Color::from_hex(0x9C6CFF);

        src_lib.games = {v1, g2};
        CHECK(save_library_cache(tmp_dir, src_lib));

        LibraryData dst_lib;
        CHECK(load_library_cache(tmp_dir, "assets", dst_lib));
        CHECK(!dst_lib.using_mock_data);
        CHECK(dst_lib.games.size() == 2);
        CHECK(dst_lib.games[0].id == "PCSE00120");
        CHECK(dst_lib.games[0].cover_path == "ur0:appmeta/PCSE00120/icon0.png");
        CHECK(dst_lib.games[1].rom_path == "ux0:roms/gba/Advance Wars (USA).gba");
        CHECK(dst_lib.games[1].core_name == "gpsp_libretro");
        CHECK(dst_lib.folders.size() == 2);  // PS Vita + GBA smart folders rebuilt!
    }

    // 21. IGDB & LaunchBox Games Database scraper helpers, JSON parsing & metadata persistence
    {
        CHECK(clean_game_title_for_scrape("Persona 4 Golden (USA) [Rev 1]") == "Persona 4 Golden");
        CHECK(clean_game_title_for_scrape("Gravity Rush™ (Europe)") == "Gravity Rush");
        CHECK(normalize_match_key("The Legend of Zelda: Ocarina of Time") == "thelegendofzeldaocarinaoftime");
        CHECK(igdb_platform_id(PlatformKind::PsVita) == 46);
        CHECK(igdb_platform_id(PlatformKind::Psp) == 38);
        CHECK(igdb_platform_id(PlatformKind::Gba) == 24);
        CHECK(std::string(launchbox_platform_name(PlatformKind::PsVita)) == "Sony Playstation Vita");
        CHECK(std::string(launchbox_platform_name(PlatformKind::Ps1)) == "Sony Playstation");

        const std::string igdb_sample = R"({
          "found": true,
          "id": 2909,
          "name": "Persona 4 Golden",
          "summary": "An enhanced RPG set in rural Inaba.",
          "developer": "Atlus",
          "publisher": "Atlus USA",
          "releaseYear": "2012",
          "cover": { "image_id": "co1r7f" },
          "artworks": [{ "image_id": "ar9xy" }],
          "screenshots": [{ "image_id": "sc7ab" }]
        })";
        IgdbResult ir = parse_igdb_json(igdb_sample);
        CHECK(ir.found);
        CHECK(ir.name == "Persona 4 Golden");
        CHECK(ir.developer == "Atlus");
        CHECK(ir.cover_url.find("co1r7f") != std::string::npos);
        CHECK(ir.banner_url.find("ar9xy") != std::string::npos);

        std::unordered_map<std::string, ScrapedMetadata> smap;
        ScrapedMetadata sm;
        sm.game_id = "PCSE00120";
        sm.title = "Persona 4 Golden";
        sm.summary = "An enhanced RPG set in rural Inaba.";
        sm.developer = "Atlus";
        sm.release_year = "2012";
        sm.cover_path = tmp_dir + "/p4g_cover.jpg";
        sm.hero_path = tmp_dir + "/p4g_hero.jpg";
        sm.logo_path = tmp_dir + "/p4g_logo.png";
        sm.source = "iiDB + IGDB";
        sm.frames="test|100,240,";
        sm.gallery="one.png|two.png|";
        sm.box="box.png";
        sm.sound="clip.audio";
        smap[sm.game_id] = sm;
        CHECK(save_scraped_meta(tmp_dir, smap));
        auto smap_in = load_scraped_meta(tmp_dir);
        CHECK(smap_in.count("PCSE00120") == 1);
        CHECK(smap_in.at(sm.game_id).frames==sm.frames);
        CHECK(smap_in.at(sm.game_id).gallery==sm.gallery);
        CHECK(smap_in.at(sm.game_id).sound==sm.sound);
        CHECK(smap_in.at(sm.game_id).box==sm.box);
        CHECK(smap_in["PCSE00120"].developer == "Atlus");
        CHECK(smap_in["PCSE00120"].logo_path == tmp_dir + "/p4g_logo.png");
    }

    // 22. Silk Pod catalog JSON parser & offline fallback themes
    {
        const std::string silk_sample = R"([
          {
            "id": "mint-breeze",
            "name": "Mint Breeze",
            "author": "KansoMirai",
            "description": "Soft spring mint theme with floating cards.",
            "category": "Light",
            "version": "1.4.0",
            "dateAdded": "2026-04-12T00:00:00Z",
            "downloads": 1240,
            "likes": 318,
            "featured": true
          }
        ])";
        auto items = parse_silk_catalog_json(silk_sample, false);
        CHECK(items.size() == 1);
        CHECK(items[0].id == "mint-breeze");
        CHECK(items[0].name == "Mint Breeze");
        CHECK(items[0].author == "KansoMirai");
        CHECK(items[0].downloads == 1240);
        CHECK(items[0].likes == 318);
        CHECK(items[0].featured == true);

        auto fallbacks = builtin_silk_fallback_items();
        CHECK(fallbacks.size() >= 4);
    }

    std::filesystem::remove_all(tmp_dir);
    std::printf("ALL 22 COCOON CORE UNIT TEST SUITES PASSED!\n");
    return 0;
}
