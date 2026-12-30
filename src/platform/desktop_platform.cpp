#include "platform/desktop_platform.hpp"

#include <cstdio>
#include <ctime>

#include "core/config.hpp"
#include "data/sfo_parser.hpp"

namespace cocoon {

DesktopPlatform::DesktopPlatform(std::string asset_root, std::string data_root)
    : asset_root_(std::move(asset_root)), data_root_(std::move(data_root)) {}

DesktopPlatform::~DesktopPlatform() { shutdown(); }

bool DesktopPlatform::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "[Desktop] SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }

    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    std::string title = std::string(config::kDisplayName) + " Vita — Desktop Preview (960x544)";
    window_ = SDL_CreateWindow(title.c_str(), SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               config::kScreenWidth, config::kScreenHeight,
                               SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN);
    if (!window_) {
        std::fprintf(stderr, "[Desktop] SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }

    // Optional SDL2 audio (silently skipped in headless Xvfb environments without audio device)
    SDL_AudioSpec want{}, have{};
    want.freq = 44100;
    want.format = AUDIO_S16LSB;
    want.channels = 2;
    want.samples = 1024;
    audio_dev_ = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (audio_dev_ != 0) {
        SDL_PauseAudioDevice(audio_dev_, 0);
    }
    SDL_StartTextInput();
    return true;
}

void DesktopPlatform::shutdown() {
    SDL_StopTextInput();
    if (audio_dev_ != 0) {
        SDL_CloseAudioDevice(audio_dev_);
        audio_dev_ = 0;
    }
    if (window_) {
        SDL_DestroyWindow(window_);
        window_ = nullptr;
    }
    SDL_Quit();
}

void DesktopPlatform::set_system_volume(int vol) {
    if (vol < 0) vol = 0;
    if (vol > 30) vol = 30;
    sim_volume_ = vol;
}

void DesktopPlatform::poll_input(InputState& out, float dt_sec) {
    out = InputState{};

    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT) out.quit_requested = true;
        else if (ev.type == SDL_TEXTINPUT) {
            for (const char* p = ev.text.text; *p; ++p) {
                unsigned char c = static_cast<unsigned char>(*p);
                if (c >= 32 && c < 127) out.typed_chars.push_back(static_cast<char>(c));
            }
        } else if (ev.type == SDL_KEYDOWN && ev.key.keysym.scancode == SDL_SCANCODE_BACKSPACE) {
            out.backspace_pressed = true;
        }
    }

    const uint8_t* keys = SDL_GetKeyboardState(nullptr);
    uint32_t held = 0;
    if (keys[SDL_SCANCODE_UP] || keys[SDL_SCANCODE_W]) held |= static_cast<uint32_t>(Action::Up);
    if (keys[SDL_SCANCODE_DOWN] || keys[SDL_SCANCODE_S]) held |= static_cast<uint32_t>(Action::Down);
    if (keys[SDL_SCANCODE_LEFT] || keys[SDL_SCANCODE_A]) held |= static_cast<uint32_t>(Action::Left);
    if (keys[SDL_SCANCODE_RIGHT] || keys[SDL_SCANCODE_D]) held |= static_cast<uint32_t>(Action::Right);
    if (keys[SDL_SCANCODE_RETURN] || keys[SDL_SCANCODE_SPACE] || keys[SDL_SCANCODE_Z])
        held |= static_cast<uint32_t>(Action::Confirm);
    if (keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_BACKSPACE] || keys[SDL_SCANCODE_X])
        held |= static_cast<uint32_t>(Action::Cancel);
    if (keys[SDL_SCANCODE_I] || keys[SDL_SCANCODE_C]) held |= static_cast<uint32_t>(Action::Info);
    if (keys[SDL_SCANCODE_M] || keys[SDL_SCANCODE_V]) held |= static_cast<uint32_t>(Action::Menu);
    if (keys[SDL_SCANCODE_TAB]) held |= static_cast<uint32_t>(Action::Start);
    if (keys[SDL_SCANCODE_F]) held |= static_cast<uint32_t>(Action::Select);
    if (keys[SDL_SCANCODE_Q] || keys[SDL_SCANCODE_PAGEUP]) held |= static_cast<uint32_t>(Action::L1);
    if (keys[SDL_SCANCODE_E] || keys[SDL_SCANCODE_PAGEDOWN]) held |= static_cast<uint32_t>(Action::R1);

    uint32_t pressed = held & ~prev_held_;
    for (int bit = 0; bit < 4; ++bit) {
        uint32_t mask = 1u << bit;
        if (held & mask) {
            if (pressed & mask) {
                repeat_timers_[bit] = 0.30f;
            } else {
                repeat_timers_[bit] -= dt_sec;
                if (repeat_timers_[bit] <= 0.0f) {
                    pressed |= mask;
                    repeat_timers_[bit] = 0.055f;
                }
            }
        } else {
            repeat_timers_[bit] = 0.0f;
        }
    }

    out.held = held;
    out.pressed = pressed;
    prev_held_ = held;

    int mx = 0, my = 0;
    uint32_t mb = SDL_GetMouseState(&mx, &my);
    bool down = (mb & SDL_BUTTON(SDL_BUTTON_LEFT)) != 0;
    out.touch_pos = {static_cast<float>(mx), static_cast<float>(my)};
    out.touch_down = down;
    out.touch_pressed = down && !prev_mouse_down_;
    out.touch_released = !down && prev_mouse_down_;
    if (down && prev_mouse_down_) {
        out.touch_delta = {out.touch_pos.x - prev_mouse_pos_.x, out.touch_pos.y - prev_mouse_pos_.y};
    }
    prev_mouse_down_ = down;
    prev_mouse_pos_ = out.touch_pos;
}

SystemTelemetry DesktopPlatform::telemetry() {
    SystemTelemetry t;
    t.battery_percent = 87;
    t.battery_charging = false;
    t.wifi_connected = true;
    t.system_volume = sim_volume_;
    t.platform_label = "Desktop Preview";

    std::time_t now = std::time(nullptr);
    std::tm lt{};
    localtime_r(&now, &lt);
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    t.clock_text = buf;
    return t;
}

void DesktopPlatform::play_sfx(const std::string& sfx_name) {
    if (!sound_enabled_ || audio_dev_ == 0) return;
    auto it = sfx_cache_.find(sfx_name);
    if (it == sfx_cache_.end()) {
        std::string path = asset_root_ + "/audio/sfx/" + sfx_name + ".wav";
        SDL_AudioSpec spec{};
        uint8_t* buf = nullptr;
        uint32_t len = 0;
        if (SDL_LoadWAV(path.c_str(), &spec, &buf, &len)) {
            WavClip clip;
            clip.pcm.assign(buf, buf + len);
            SDL_FreeWAV(buf);
            it = sfx_cache_.emplace(sfx_name, std::move(clip)).first;
        } else {
            return;
        }
    }
    if (!it->second.pcm.empty()) {
        SDL_ClearQueuedAudio(audio_dev_);
        SDL_QueueAudio(audio_dev_, it->second.pcm.data(), static_cast<uint32_t>(it->second.pcm.size()));
    }
}

LaunchResult DesktopPlatform::launch_game(const GameItem& item, bool /*mock_mode*/) {
    LaunchResult r;
    r.ok = true;
    r.simulated = true;
    switch (item.backend) {
        case LaunchBackend::VitaApp:
            r.uri_or_command = build_vita_app_uri(item.title_id);
            break;
        case LaunchBackend::RetroArch:
            r.uri_or_command = build_retroarch_uri(item.core_name, item.rom_path);
            break;
        case LaunchBackend::Emu4VitaPlus:
            r.uri_or_command = build_emu4vita_uri(item.core_name, item.rom_path);
            break;
        default:
            r.uri_or_command = "adrenaline://autorun?path=" + item.rom_path;
            break;
    }
    r.message = "Simulated launch (" + r.uri_or_command + ")";
    return r;
}

}  // namespace cocoon
