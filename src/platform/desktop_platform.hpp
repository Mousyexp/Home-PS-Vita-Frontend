#pragma once

#include <SDL2/SDL.h>

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

#include "platform/platform.hpp"

namespace cocoon {

class DesktopPlatform final : public IPlatform {
public:
    explicit DesktopPlatform(std::string asset_root, std::string data_root);
    ~DesktopPlatform() override;

    bool init() override;
    void shutdown() override;
    void poll_input(InputState& out, float dt_sec) override;
    SystemTelemetry telemetry() override;

    std::string asset_root() const override { return asset_root_; }
    std::string data_root() const override { return data_root_; }
    bool is_vita_hardware_build() const override { return false; }

    void play_sfx(const std::string& sfx_name) override;
    void set_sound_enabled(bool enabled) override { sound_enabled_ = enabled; }
    int get_system_volume() override { return sim_volume_; }
    void set_system_volume(int vol) override;

    ReturnPluginStatus detect_return_plugin() override { return ReturnPluginStatus::None; }
    LaunchResult launch_game(const GameItem& item, bool mock_mode) override;

    SDL_Window* window() const { return window_; }

private:
    struct WavClip {
        std::vector<uint8_t> pcm;
    };

    SDL_Window* window_ = nullptr;
    SDL_AudioDeviceID audio_dev_ = 0;
    std::string asset_root_;
    std::string data_root_;
    bool sound_enabled_ = true;
    int sim_volume_ = 22;

    uint32_t prev_held_ = 0;
    std::array<float, 12> repeat_timers_{};
    bool prev_mouse_down_ = false;
    Vec2 prev_mouse_pos_{};
    std::unordered_map<std::string, WavClip> sfx_cache_;
};

}  // namespace cocoon
