#pragma once

#include <cstdint>
#include <string>

#include "core/types.hpp"

namespace cocoon {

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
};

struct SystemTelemetry {
    int battery_percent = 100;
    bool battery_charging = false;
    bool wifi_connected = true;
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

    virtual void play_sfx(const std::string& sfx_name) = 0;
    virtual void set_sound_enabled(bool enabled) = 0;

    virtual ReturnPluginStatus detect_return_plugin() = 0;
    virtual LaunchResult launch_game(const GameItem& item, bool mock_mode) = 0;
    virtual bool consume_playtime_logs(std::vector<std::pair<std::string, int>>& out_entries) {
        out_entries.clear();
        return false;
    }
};

}  // namespace cocoon
