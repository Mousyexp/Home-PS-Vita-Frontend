#pragma once

#include <array>
#include <string>
#include <unordered_map>
#include <vector>

#include "platform/platform.hpp"

namespace cocoon {

class VitaPlatform final : public IPlatform {
public:
    VitaPlatform() = default;
    ~VitaPlatform() override;

    bool init() override;
    void shutdown() override;
    void poll_input(InputState& out, float dt_sec) override;
    SystemTelemetry telemetry() override;

    std::string asset_root() const override { return "app0:assets"; }
    std::string data_root() const override;
    bool is_vita_hardware_build() const override { return true; }

    void play_sfx(const std::string& sfx_name) override;
    void set_sound_enabled(bool enabled) override { sound_enabled_ = enabled; }

    int get_system_volume() override;
    void set_system_volume(int vol_0_to_30) override;
    bool request_sleep() override;
    bool request_reboot() override;
    bool prompt_text_input(const std::string& title,
                           const std::string& initial,
                           std::string& out_text) override;
    std::string installed_runners_summary() override;

    ReturnPluginStatus detect_return_plugin() override;
    LaunchResult launch_game(const GameItem& item, bool mock_mode) override;
    bool consume_playtime_logs(std::vector<std::pair<std::string, int>>& out_entries) override;

private:
    bool enter_is_circle_ = false;
    bool sound_enabled_ = true;
    int audio_port_ = -1;
    uint32_t prev_held_ = 0;
    std::array<float, 12> repeat_timers_{};
    bool prev_touch_down_ = false;
    Vec2 prev_touch_pos_{};
    ReturnPluginStatus cached_return_plugin_ = ReturnPluginStatus::None;
    std::unordered_map<std::string, std::vector<int16_t>> sfx_pcm_;
};

}  // namespace cocoon
