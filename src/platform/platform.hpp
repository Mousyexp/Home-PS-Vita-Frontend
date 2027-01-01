#pragma once

#include <cstdint>
#include <string>

#include "core/types.hpp"

namespace cocoon {

// Keep repeated presses short enough to avoid stacking long effects.
inline std::string ui_clip(const std::string& e) {
    if (e=="page_change" || e=="iisu_menu_nav" || e=="hero_info_tab" || e=="log_cursor") return "navigate";
    if (e=="back" || e=="iisu_exit_apps" || e=="hero_info_off" || e=="start_modal_close" ||
        e=="toggle_off" || e=="place") return "iisu_close";
    if (e=="folder_open" || e=="iisu_open_apps" || e=="hero_info_on" || e=="start_modal_open" ||
        e=="status_open" || e=="toggle" || e=="pickup" || e=="select" || e=="iisu_context" ||
        e=="iisu_game" || e=="iisu_app" || e=="iisu_rom") return "iisu_open";
    return e;
}

enum class Action : uint32_t {
    None        = 0,
    Up          = 1u << 0,
    Down        = 1u << 1,
    Left        = 1u << 2,
    Right       = 1u << 3,
    Confirm     = 1u << 4,  // Cross (or Circle on JP/Asian Vita) / Enter / Space
    Cancel      = 1u << 5,  // Circle (or Cross) / Escape / Backspace
    Info        = 1u << 6,  // Square / I (Single-Screen Game Info)
    Menu        = 1u << 7,  // Triangle / M (Item Context Menu)
    Start       = 1u << 8,  // Start / Tab (Start Menu)
    Select      = 1u << 9,  // Select / F (Quick Toggle / Search)
    L1          = 1u << 10, // L Trigger / Q (Page Prev / Zoom Out)
    R1          = 1u << 11, // R Trigger / E (Page Next / Zoom In)
};

inline uint32_t operator|(Action a, Action b) {
    return static_cast<uint32_t>(a) | static_cast<uint32_t>(b);
}
inline bool has_action(uint32_t mask, Action a) {
    return (mask & static_cast<uint32_t>(a)) != 0;
}

struct InputState {
    uint32_t pressed = 0;   // Edge-triggered + key-repeat actions
    uint32_t held = 0;      // Currently held actions
    bool quit_requested = false;

    bool touch_down = false;
    bool touch_pressed = false;
    bool touch_released = false;
    Vec2 touch_pos{};
    Vec2 touch_delta{};

    // Desktop keyboard text input for Search / Folder naming (Vita uses SceImeDialog)
    std::string typed_chars;
    bool backspace_pressed = false;
};

struct SystemTelemetry {
    int battery_percent = 100;
    bool battery_charging = false;
    bool wifi_connected = true;
    int system_volume = 22;  // 0..30 on PS Vita
    std::string clock_text = "12:00";
    std::string platform_label = "Desktop";
    bool enter_is_circle = false;
};

struct LaunchResult {
    bool ok = false;
    bool simulated = false;
    std::string uri_or_command;
    std::string message;
};

struct RunnerStatus {
    std::string title_id;
    std::string name;
    std::string systems;
    bool installed = false;
};

class IPlatform {
public:
    virtual ~IPlatform() = default;

    virtual bool init() = 0;
    virtual void shutdown() = 0;
    virtual void poll_input(InputState& out, float dt_sec) = 0;
    virtual SystemTelemetry telemetry() = 0;

    virtual std::string asset_root() const = 0;
    virtual std::string data_root() const = 0;
    virtual bool is_vita_hardware_build() const = 0;

    virtual int music_state() const { return 0; }
    virtual void toggle_music() {}
    virtual void play_sfx(const std::string& sfx_name) = 0;
    virtual void set_sound_enabled(bool enabled) = 0;

    // Hardware controls (real Vita SDK on hardware, safe simulated behavior on Desktop)
    virtual int get_system_volume() { return 22; }
    virtual void set_system_volume(int /*vol_0_to_30*/) {}
    virtual bool open_friends() { return false; }
    virtual bool request_sleep() { return false; }
    virtual bool request_reboot() { return false; }
    virtual bool prompt_text_input(const std::string& /*title*/,
                                   const std::string& /*initial*/,
                                   std::string& /*out_text*/) {
        return false;
    }
    virtual std::string installed_runners_summary() {
        return "Mock (Adrenaline, AdrBooter, RetroArch, Emu4Vita++, DaedalusX64, Flycast, DSVita, Azahar 3DS, FAKE-08)";
    }
    virtual std::vector<RunnerStatus> query_installed_runners() {
        return {
            {"PSPEMUCFW", "Adrenaline",        "PSP / PS1 (ePSP)", true},
            {"RETROLNCR", "Adrenaline Booter", "PSP / PS1 (boot.bin)", true},
            {"RETROVITA", "RetroArch",         "PS1/GBA/SNES/NES/MD", true},
            {"EMU4VPLUS", "Emu4Vita++",        "SNES/GBA/NES/MD/PS1", true},
            {"DEDALOX64", "DaedalusX64",       "Nintendo 64", true},
            {"FLYCASTDC", "Flycast",           "Sega Dreamcast", true},
            {"DSVITA000", "DSVita",            "Nintendo DS", true},
            {"AZAHARPSV", "Azahar 3DS",        "Nintendo 3DS", true},
            {"FAKE00008", "FAKE-08",           "PICO-8 Fantasy", true},
        };
    }

    virtual ReturnPluginStatus detect_return_plugin() = 0;
    virtual LaunchResult launch_game(const GameItem& item, bool mock_mode) = 0;
    virtual bool consume_playtime_logs(std::vector<std::pair<std::string, int>>& out_entries) {
        out_entries.clear();
        return false;
    }
};

}  // namespace cocoon
