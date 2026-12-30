#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <vector>

#include "core/config.hpp"
#include "data/sfo_parser.hpp"
#include "data/state_store.hpp"
#include "platform/return_plugins.hpp"

#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

using namespace cocoon;

static std::vector<uint8_t> make_fake_sfo(const std::string& title, const std::string& tid) {
    // Minimal valid PSF/SFO binary with 2 UTF-8 string entries: TITLE and TITLE_ID
    std::vector<uint8_t> keys;
    auto push_str = [&](std::vector<uint8_t>& buf, const std::string& s) -> uint32_t {
        uint32_t off = static_cast<uint32_t>(buf.size());
        buf.insert(buf.end(), s.begin(), s.end());
        buf.push_back(0);
        return off;
    };
    uint32_t k_title = push_str(keys, "TITLE");
    uint32_t k_tid = push_str(keys, "TITLE_ID");
    while (keys.size() % 4 != 0) keys.push_back(0);

    std::vector<uint8_t> vals;
    uint32_t v_title = push_str(vals, title);
    uint32_t v_tid = push_str(vals, tid);

    uint32_t key_table_off = 20 + 2 * 16;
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
    wr32(16, 2);

    // Entry 0: TITLE
    wr16(20 + 0, static_cast<uint16_t>(k_title));
    wr16(20 + 2, 0x0204);
    wr32(20 + 4, static_cast<uint32_t>(title.size() + 1));
    wr32(20 + 8, static_cast<uint32_t>(title.size() + 1));
    wr32(20 + 12, v_title);

    // Entry 1: TITLE_ID
    wr16(36 + 0, static_cast<uint16_t>(k_tid));
    wr16(36 + 2, 0x0204);
    wr32(36 + 4, static_cast<uint32_t>(tid.size() + 1));
    wr32(36 + 8, static_cast<uint32_t>(tid.size() + 1));
    wr32(36 + 12, v_tid);

    std::memcpy(out.data() + key_table_off, keys.data(), keys.size());
    std::memcpy(out.data() + data_table_off, vals.data(), vals.size());
    return out;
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

    // 5. Return-plugin mutual exclusion guard (VAL vs Return-to-Launcher)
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

    std::filesystem::remove_all(tmp_dir);
    std::printf("ALL COCOON CORE UNIT TESTS PASSED!\n");
    return 0;
}
