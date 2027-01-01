#pragma once

#include <array>
#include <atomic>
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

    int music_state() const override { return music_.load(); }
    void toggle_music() override { music_.store(music_.load()==1?2:1); }
    void play_sfx(const std::string& sfx_name) override;
    void set_sound_enabled(bool enabled) override { sound_enabled_ = enabled; }

    int get_system_volume() override;
    void set_system_volume(int vol_0_to_30) override;
    bool open_friends() override;
    bool request_sleep() override;
    bool request_reboot() override;
    bool prompt_text_input(const std::string& title,
                           const std::string& initial,
                           std::string& out_text) override;
    std::string installed_runners_summary() override;
    std::vector<RunnerStatus> query_installed_runners() override;

    ReturnPluginStatus detect_return_plugin() override;
    LaunchResult launch_game(const GameItem& item, bool mock_mode) override;
    bool consume_playtime_logs(std::vector<std::pair<std::string, int>>& out_entries) override;

private:
    static int audio_thread_entry(unsigned int args, void* argp);
    void audio_thread_loop();
    void preload_all_sfx();

    struct ActiveVoice {
        const std::vector<int16_t>* pcm = nullptr;
        size_t pos = 0;
    };

    SystemTelemetry cached_telemetry_{};
    uint64_t telemetry_until_=0;
    bool enter_is_circle_ = false;
    bool sound_enabled_ = true;
    bool net_initialized_ = false;
    bool netctl_initialized_ = false;
    std::vector<uint8_t> net_mem_;

    std::atomic<int> music_{0}; // stopped, playing, paused, missing/invalid
    int audio_port_ = -1;
    int audio_thread_ = -1;
    int audio_mutex_ = -1;
    volatile bool audio_running_ = false;
    std::array<ActiveVoice, 8> active_voices_{};

    uint32_t prev_held_ = 0;
    std::array<float, 12> repeat_timers_{};
    bool prev_touch_down_ = false;
    Vec2 prev_touch_pos_{};
    ReturnPluginStatus cached_return_plugin_ = ReturnPluginStatus::None;
    std::unordered_map<std::string, std::vector<int16_t>> sfx_pcm_;
};

}  // namespace cocoon
