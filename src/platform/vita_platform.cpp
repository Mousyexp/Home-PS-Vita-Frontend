#include "platform/vita_platform.hpp"
#include "gba/player.hpp"

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include "platform/music_stream.hpp"
#include <psp2/avconfig.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>
#include <vita2d.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#include "core/config.hpp"
#include "data/adrenaline_boot.hpp"
#include "data/sfo_parser.hpp"
#include "platform/return_plugins.hpp"

namespace cocoon {

namespace {

constexpr const char* kValDir = "ux0:data/VitaAutoLauncher";
constexpr int kAudioChunkFrames = 256;  // 5.3ms low-latency buffer @ 48kHz

std::string read_file_str(const std::string& path) {
    std::ifstream ifs(path);
    if (!ifs) return {};
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return oss.str();
}

void write_small_file(const std::string& path, const std::string& text) {
    SceUID fd = sceIoOpen(path.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (fd >= 0) {
        sceIoWrite(fd, text.data(), text.size());
        sceIoClose(fd);
    }
}

bool load_wav_pcm_48000_stereo(const std::string& path, std::vector<int16_t>& out_pcm) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    char riff[12]{};
    if (!ifs.read(riff, 12)) return false;
    if (std::memcmp(riff, "RIFF", 4) != 0 || std::memcmp(riff + 8, "WAVE", 4) != 0) return false;

    while (ifs) {
        char hdr[8]{};
        if (!ifs.read(hdr, 8)) return false;
        uint32_t chunk_sz = static_cast<uint8_t>(hdr[4]) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(hdr[5])) << 8) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(hdr[6])) << 16) |
                            (static_cast<uint32_t>(static_cast<uint8_t>(hdr[7])) << 24);
        if (std::memcmp(hdr, "data", 4) == 0) {
            if (chunk_sz < 4) return false;
            out_pcm.resize(chunk_sz / sizeof(int16_t));
            return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out_pcm.data()),
                                              static_cast<std::streamsize>(out_pcm.size() * sizeof(int16_t))));
        }
        std::streamoff skip = static_cast<std::streamoff>(chunk_sz) + (chunk_sz & 1u);
        ifs.seekg(skip, std::ios::cur);
    }
    return false;
}

}  // namespace

VitaPlatform::~VitaPlatform() { shutdown(); }

std::string VitaPlatform::data_root() const {
    return std::string("ux0:data/") + config::kDisplayName;
}

int VitaPlatform::audio_thread_entry(unsigned int /*args*/, void* argp) {
    auto* self = *reinterpret_cast<VitaPlatform**>(argp);
    if (self) self->audio_thread_loop();
    return 0;
}

void VitaPlatform::preload_all_sfx() {
    static constexpr const char* kAllSfx[] = {
        "navigate", "pop", "select", "back", "folder_open", "launch",
        "zoom_in", "zoom_out", "toggle", "toggle_off", "context_menu",
        "start_modal_open", "status_open", "status_close", "open_edit",
        "favorite", "hero_info_on", "hero_info_off", "hero_info_tab",
        "page_change", "pickup", "place", "slider_up", "slider_down",
        "saving", "saving_end", "download_complete", "window_item_pop",
        "silk_cursor", "silk_select", "silk_back", "silk_carousel",
        "silk_downloading", "silk_download_complete", "silk_like", "silk_search",
        "load", "source_loading", "source_loading_complete", "item_animate_in",
        "log_cursor", "log_select", "log_back",
        "picnic_cursor", "picnic_select", "picnic_back",
        "grub_hi", "grub_bye",
        "iisu_open", "iisu_close", "iisu_context", "iisu_friends",
        "iisu_app", "iisu_game", "iisu_rom",
        "iisu_open_apps", "iisu_exit_apps", "iisu_key_click", "iisu_menu_nav",
    };
    for (const char* name : kAllSfx) {
        // play_sfx resolves aliases before lookup. Only store reachable clips.
        if (ui_clip(name)!=name) continue;
        std::vector<int16_t> pcm;
        if (load_wav_pcm_48000_stereo(asset_root() + "/audio/sfx/" + name + ".wav", pcm)) {
            if (pcm.size() > 48000 * 2 * 2) pcm.resize(48000 * 2 * 2);
            sfx_pcm_.emplace(name, std::move(pcm));
        }
    }
}

void VitaPlatform::audio_thread_loop() {
    // Continuous 8-voice polyphonic 48kHz stereo mixer on SCE_AUDIO_OUT_PORT_TYPE_MAIN.
    // Feeding continuous output keeps Vita audio DMA warm so short transients (like 4ms navigate)
    // NEVER clip and rapid D-pad navigation overlaps cleanly just like Cocoon's Android SoundPool!
    constexpr size_t kChunkSamples = static_cast<size_t>(kAudioChunkFrames * 2);
    std::array<int32_t, kChunkSamples> mix_buf{};
    std::array<int16_t, kChunkSamples> out_buf{};

    MusicStream song;
    const auto path=data_root()+"/music.wav";
    while (audio_running_) {
        mix_buf.fill(0);
        bool any_active = false;
        #ifdef HOME_GBA
        any_active=gba::mix(mix_buf.data(),kChunkSamples);
#ifdef HOME_GB
        any_active=gb::mix(mix_buf.data(),kChunkSamples)||any_active;
        if(!gb::playing())
#endif
#ifdef HOME_CONSOLES
        any_active=console::mix(mix_buf.data(),kChunkSamples)||any_active;
        if(!console::playing())
#endif
        if(!gba::playing())
#endif
        if(music_.load()==1){
            if(!song.ready() && !song.open(path.c_str()))music_.store(3);
            else {
                auto count=song.read(out_buf.data(),kChunkSamples);
                for(size_t i=0;i<count;i++)mix_buf[i]=out_buf[i]/2;
                any_active=count>0;
                if(!song.ready())music_.store(0);
            }
        }

        if (audio_mutex_ >= 0 && sceKernelLockMutex(audio_mutex_, 1, nullptr) >= 0) {
            for (auto& v : active_voices_) {
                if (!v.pcm) continue;
                const auto& data = *v.pcm;
                size_t rem = (v.pos < data.size()) ? (data.size() - v.pos) : 0;
                if (rem == 0) {
                    v.pcm = nullptr;
                    v.pos = 0;
                    continue;
                }
                any_active = true;
                size_t n = std::min(kChunkSamples, rem);
                for (size_t i = 0; i < n; ++i) {
                    mix_buf[i] += static_cast<int32_t>(data[v.pos + i]);
                }
                v.pos += n;
                if (v.pos >= data.size()) {
                    v.pcm = nullptr;
                    v.pos = 0;
                }
            }
            sceKernelUnlockMutex(audio_mutex_, 1);
        }

        if (any_active) {
            for (size_t i = 0; i < kChunkSamples; ++i) {
                int32_t s = mix_buf[i];
                if (s > 32767) s = 32767;
                else if (s < -32768) s = -32768;
                out_buf[i] = static_cast<int16_t>(s);
            }
        } else {
            out_buf.fill(0);
        }

        if (audio_port_ >= 0) {
            sceAudioOutOutput(audio_port_, out_buf.data());
        }
    }
}

bool VitaPlatform::init() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    SceAppUtilInitParam init_param{};
    SceAppUtilBootParam boot_param{};
    sceAppUtilInit(&init_param, &boot_param);

    SceCommonDialogConfigParam cd_param{};
    sceCommonDialogConfigParamInit(&cd_param);
    sceCommonDialogSetConfigParam(&cd_param);

    int enter_btn = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter_btn) == 0) {
        enter_is_circle_ = (enter_btn == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE);
    }

    // Initialize Net & NetCtl cleanly for live Wi-Fi icon status on real PS Vita hardware
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_NET) != SCE_SYSMODULE_LOADED) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    }
    if (sceNetShowNetstat() == static_cast<int>(SCE_NET_ERROR_ENOTINIT)) {
        net_mem_.assign(16 * 1024, 0);
        SceNetInitParam net_param{};
        net_param.memory = net_mem_.data();
        net_param.size = static_cast<int>(net_mem_.size());
        net_param.flags = 0;
        if (sceNetInit(&net_param) >= 0) {
            net_initialized_ = true;
        }
    }
    if (sceNetCtlInit() >= 0) {
        netctl_initialized_ = true;
    }

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(data_root().c_str(), 0777);

    // Preload all 24 real 48kHz Cocoon SFX into RAM once so first button presses never stall on I/O!
    preload_all_sfx();

    // Continuous 48 kHz stereo MAIN audio port (5.3ms chunks, 8-voice polyphony)
    audio_port_ = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, kAudioChunkFrames, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (audio_port_ >= 0) {
        audio_mutex_ = sceKernelCreateMutex("cocoon_sfx_mtx", 0, 0, nullptr);
        audio_running_ = true;
        audio_thread_ = sceKernelCreateThread("cocoon_sfx_thr", &VitaPlatform::audio_thread_entry,
                                              0x100000F8, 0x10000, 0, 0, nullptr);
        if (audio_thread_ >= 0 && audio_mutex_ >= 0) {
            VitaPlatform* self = this;
            sceKernelStartThread(audio_thread_, sizeof(self), &self);
        } else {
            audio_running_ = false;
        }
    }

    cached_return_plugin_ = detect_return_plugin();
    return true;
}

void VitaPlatform::shutdown() {
    if (audio_running_) {
        audio_running_ = false;
        if (audio_thread_ >= 0) {
            sceKernelWaitThreadEnd(audio_thread_, nullptr, nullptr);
            sceKernelDeleteThread(audio_thread_);
            audio_thread_ = -1;
        }
    }
    if (audio_mutex_ >= 0) {
        sceKernelDeleteMutex(audio_mutex_);
        audio_mutex_ = -1;
    }
    if (audio_port_ >= 0) {
        sceAudioOutReleasePort(audio_port_);
        audio_port_ = -1;
    }
    if (netctl_initialized_) {
        sceNetCtlTerm();
        netctl_initialized_ = false;
    }
    if (net_initialized_) {
        sceNetTerm();
        net_initialized_ = false;
    }
    sceAppUtilShutdown();
}

void VitaPlatform::poll_input(InputState& out, float dt_sec) {
    out = InputState{};

    SceCtrlData pad{};
    sceCtrlPeekBufferPositive(0, &pad, 1);

    uint32_t held = 0;
    if ((pad.buttons & SCE_CTRL_UP) || pad.ly < 64) held |= static_cast<uint32_t>(Action::Up);
    if ((pad.buttons & SCE_CTRL_DOWN) || pad.ly > 192) held |= static_cast<uint32_t>(Action::Down);
    if ((pad.buttons & SCE_CTRL_LEFT) || pad.lx < 64) held |= static_cast<uint32_t>(Action::Left);
    if ((pad.buttons & SCE_CTRL_RIGHT) || pad.lx > 192) held |= static_cast<uint32_t>(Action::Right);

    uint32_t confirm_btn = enter_is_circle_ ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS;
    uint32_t cancel_btn  = enter_is_circle_ ? SCE_CTRL_CROSS  : SCE_CTRL_CIRCLE;
    if (pad.buttons & confirm_btn) held |= static_cast<uint32_t>(Action::Confirm);
    if (pad.buttons & cancel_btn)  held |= static_cast<uint32_t>(Action::Cancel);
    if (pad.buttons & SCE_CTRL_SQUARE)   held |= static_cast<uint32_t>(Action::Info);
    if (pad.buttons & SCE_CTRL_TRIANGLE) held |= static_cast<uint32_t>(Action::Menu);
    if (pad.buttons & SCE_CTRL_START)    held |= static_cast<uint32_t>(Action::Start);
    if (pad.buttons & SCE_CTRL_SELECT)   held |= static_cast<uint32_t>(Action::Select);
    if (pad.buttons & SCE_CTRL_LTRIGGER) held |= static_cast<uint32_t>(Action::L1);
    if (pad.buttons & SCE_CTRL_RTRIGGER) held |= static_cast<uint32_t>(Action::R1);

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

    // Front capacitive touchscreen (1920x1088 raw -> 960x544 logical)
    SceTouchData touch{};
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) > 0 && touch.reportNum > 0) {
        out.touch_down = true;
        out.touch_pos = {
            static_cast<float>(touch.report[0].x) * 0.5f,
            static_cast<float>(touch.report[0].y) * 0.5f,
        };
    }
    out.touch_pressed = out.touch_down && !prev_touch_down_;
    out.touch_released = !out.touch_down && prev_touch_down_;
    // sceTouchPeek has no contact coordinates in the release sample.
    if (out.touch_released) out.touch_pos = prev_touch_pos_;
    if (out.touch_down && prev_touch_down_) {
        out.touch_delta = {out.touch_pos.x - prev_touch_pos_.x, out.touch_pos.y - prev_touch_pos_.y};
    }
    prev_touch_down_ = out.touch_down;
    prev_touch_pos_ = out.touch_pos;
}

SystemTelemetry VitaPlatform::telemetry() {
    const auto now=sceKernelGetProcessTimeWide();
    if(telemetry_until_ && now<telemetry_until_)return cached_telemetry_;
    SystemTelemetry t;
    int pct = scePowerGetBatteryLifePercent();
    t.battery_percent = (pct >= 0 && pct <= 100) ? pct : 100;
    t.battery_charging = scePowerIsBatteryCharging() != 0;
    t.enter_is_circle = enter_is_circle_;
    t.platform_label = "PS Vita";
    t.system_volume = get_system_volume();

    int state = 0;
    if (sceNetCtlInetGetState(&state) == 0) {
        t.wifi_connected = (state == SCE_NETCTL_STATE_CONNECTED);
    }

    SceDateTime dt{};
    if (sceRtcGetCurrentClockLocalTime(&dt) == 0) {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "%02u:%02u", dt.hour, dt.minute);
        t.clock_text = buf;
    }
    cached_telemetry_=t;
    telemetry_until_=now+250000;
    return t;
}

int VitaPlatform::get_system_volume() {
    int vol = 22;
    if (sceAVConfigGetSystemVol(&vol) == 0) {
        return std::clamp(vol, 0, 30);
    }
    return 22;
}

void VitaPlatform::set_system_volume(int vol_0_to_30) {
    telemetry_until_=0;
    sceAVConfigSetSystemVol(std::clamp(vol_0_to_30, 0, 30));
}

bool VitaPlatform::request_sleep() {
    return scePowerRequestStandby() >= 0;
}

bool VitaPlatform::request_reboot() {
    return scePowerRequestColdReset() >= 0;
}

bool VitaPlatform::prompt_text_input(const std::string& title,
                                     const std::string& initial,
                                     std::string& out_text) {
    uint16_t title_u16[64]{};
    uint16_t init_u16[128]{};
    uint16_t out_u16[513]{};

    auto to_u16 = [](const std::string& s, uint16_t* dst, size_t max_len) {
        size_t n = std::min(s.size(), max_len - 1);
        for (size_t i = 0; i < n; ++i) dst[i] = static_cast<uint8_t>(s[i]);
        dst[n] = 0;
    };
    to_u16(title, title_u16, 64);
    to_u16(initial, init_u16, 128);

    SceImeDialogParam param{};
    sceImeDialogParamInit(&param);
    param.supportedLanguages = 0;
    param.languagesForced = SCE_FALSE;
    param.type = SCE_IME_TYPE_BASIC_LATIN;
    param.option = 0;
    param.title = title_u16;
    const bool secret=title=="Personal iiDB key";
    param.maxTextLength=secret?512:64;
    if(secret)param.textBoxMode=SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD;
    param.initialText = init_u16;
    param.inputTextBuffer = out_u16;

    if (sceImeDialogInit(&param) < 0) return false;

    bool finished = false;
    while (!finished) {
        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_end_drawing();
        vita2d_common_dialog_update();
        vita2d_swap_buffers();
        if (sceImeDialogGetStatus() == SCE_COMMON_DIALOG_STATUS_FINISHED) {
            finished = true;
        }
    }

    SceImeDialogResult res{};
    sceImeDialogGetResult(&res);
    sceImeDialogTerm();

    if (res.button != SCE_IME_DIALOG_BUTTON_ENTER) return false;

    std::string ascii;
    for (size_t i = 0; i < 512 && out_u16[i] != 0; ++i) {
        uint16_t ch = out_u16[i];
        if (ch >= 32 && ch < 127) ascii.push_back(static_cast<char>(ch));
    }
    out_text = std::move(ascii);
    return true;
}

std::vector<RunnerStatus> VitaPlatform::query_installed_runners() {
    struct RunnerDef { const char* tid; const char* name; const char* sys; };
    static constexpr RunnerDef kRunners[] = {
        {"PSPEMUCFW", "Adrenaline",        "PSP / PS1 (ePSP)"},
        {"RETROLNCR", "Adrenaline Booter", "PSP / PS1 (boot.bin)"},
        {"RETROVITA", "RetroArch",         "PS1/GBA/SNES/NES/MD"},
        {"EMU4VPLUS", "Emu4Vita++",        "SNES/GBA/NES/MD/PS1"},
        {"DEDALOX64", "DaedalusX64",       "Nintendo 64"},
        {"FLYCASTDC", "Flycast",           "Sega Dreamcast"},
        {"DSVITA000", "DSVita",            "Nintendo DS"},
        {"AZAHARPSV", "Azahar 3DS",        "Nintendo 3DS"},
        {"FAKE00008", "FAKE-08",           "PICO-8 Fantasy"},
    };
    std::vector<RunnerStatus> out;
    out.reserve(sizeof(kRunners) / sizeof(kRunners[0]));
    for (const auto& r : kRunners) {
        SceIoStat st{};
        std::string p = std::string("ux0:app/") + r.tid + "/eboot.bin";
        bool ok = (sceIoGetstat(p.c_str(), &st) >= 0);
        out.push_back(RunnerStatus{r.tid, r.name, r.sys, ok});
    }
    return out;
}

std::string VitaPlatform::installed_runners_summary() {
    std::string list;
    for (const auto& r : query_installed_runners()) {
        if (r.installed) {
            if (!list.empty()) list += ", ";
            list += r.name;
        }
    }
    return list.empty() ? "None detected (Native Vita only)" : list;
}

void VitaPlatform::play_sfx(const std::string& event) {
    const auto sfx_name = ui_clip(event);
    if (!sound_enabled_ || audio_port_ < 0 || !audio_running_ || audio_mutex_ < 0) return;
    auto it = sfx_pcm_.find(sfx_name);
    if (it == sfx_pcm_.end() || it->second.empty()) return;

    if (sceKernelTryLockMutex(audio_mutex_, 1) >= 0) {
        size_t slot = 0;
        size_t best_pos = 0;
        bool found_free = false;
        for (size_t i = 0; i < active_voices_.size(); ++i) {
            if (!active_voices_[i].pcm) {
                slot = i;
                found_free = true;
                break;
            }
            if (active_voices_[i].pos > best_pos) {
                best_pos = active_voices_[i].pos;
                slot = i;
            }
        }
        (void)found_free;
        active_voices_[slot] = ActiveVoice{&it->second, 0};
        sceKernelUnlockMutex(audio_mutex_, 1);
    }
}

ReturnPluginStatus VitaPlatform::detect_return_plugin() {
    // taiHEN reads ux0:tai/config.txt first if present, else ur0:tai/config.txt.
    std::string cfg = read_file_str("ux0:tai/config.txt");
    if (cfg.empty()) cfg = read_file_str("ur0:tai/config.txt");
    return detect_return_plugin_from_tai_config(cfg);
}

bool VitaPlatform::consume_playtime_logs(std::vector<std::pair<std::string, int>>& out_entries) {
    out_entries.clear();
    if (cached_return_plugin_ != ReturnPluginStatus::VitaAutoLauncher) return false;
    std::string path = std::string(kValDir) + "/played.txt";
    std::string text = read_file_str(path);
    if (text.empty()) return false;
    out_entries = parse_val_played_log(text);
    sceIoRemove(path.c_str());
    return !out_entries.empty();
}

bool VitaPlatform::open_friends() {
    // System app, never a game launch or an entry in play history.
    return sceAppMgrLaunchAppByUri(0xFFFFF, "psgm:play?titleid=NPXS10006") >= 0;
}

LaunchResult VitaPlatform::launch_game(const GameItem& item, bool mock_mode) {
    LaunchResult r;
    if (mock_mode || item.backend == LaunchBackend::MockSimulated) {
        r.ok = true;
        r.simulated = true;
        r.uri_or_command = build_game_launch_uri(item);
        r.message = "Mock launch: " + item.title;
        return r;
    }

    std::string uri = build_game_launch_uri(item);
    std::string target_tid = item.title_id;

    switch (item.backend) {
        case LaunchBackend::RetroArch:    target_tid = "RETROVITA"; break;
        case LaunchBackend::Emu4VitaPlus: target_tid = "EMU4VPLUS"; break;
        case LaunchBackend::DaedalusX64:  target_tid = "DEDALOX64"; break;
        case LaunchBackend::Flycast:      target_tid = "FLYCASTDC"; break;
        case LaunchBackend::DSVita:       target_tid = "DSVITA000"; break;
        case LaunchBackend::Fake08:       target_tid = "FAKE00008"; break;
        case LaunchBackend::Azahar:       target_tid = "AZAHARPSV"; break;
        case LaunchBackend::AdrenalineAutorun: {
            // Only use RETROLNCR Bubble Booter if RETROLNCR is actually installed (avoid phantom dir creation!)
            SceIoStat st{};
            bool has_booter = (sceIoGetstat("ux0:app/RETROLNCR/eboot.bin", &st) >= 0);
            AdrenalineBootConfig bcfg;
            bcfg.rom_path = item.rom_path;
            bcfg.driver = static_cast<AdrenalineDriver>(std::min<uint8_t>(item.adrenaline_driver, 2));
            bcfg.cpu_speed = item.adrenaline_cpu;
            bcfg.high_memory = item.adrenaline_high_mem;
            if (has_booter && write_adrenaline_boot_bin("ux0:app/RETROLNCR/data", bcfg)) {
                target_tid = "RETROLNCR";
                uri = build_vita_app_uri("RETROLNCR");
            } else {
                target_tid = "PSPEMUCFW";
                sceIoMkdir("ux0:pspemu/PSP/GAME/BOOT", 0777);
                write_small_file("ux0:pspemu/PSP/GAME/BOOT/target_path.txt", item.rom_path);
                uri = build_vita_app_uri("PSPEMUCFW");
            }
            break;
        }
        default:
            break;
    }

    r.uri_or_command = uri;
    if (uri.empty()) {
        r.ok = false;
        r.message = "Unsupported launch configuration";
        return r;
    }

    // Notify VitaAutoLauncher ONLY if it is the sole active return plugin (never both!).
    if (cached_return_plugin_ == ReturnPluginStatus::VitaAutoLauncher && target_tid.size() == 9) {
        sceIoMkdir(kValDir, 0777);
        write_small_file(std::string(kValDir) + "/launched", target_tid);
    }

    int rc = sceAppMgrLaunchAppByUri(0xFFFFF, uri.c_str());
    if (rc >= 0) {
        // Retry briefly before exiting so LiveArea receives the request cleanly
        sceKernelDelayThread(10000);
        sceAppMgrLaunchAppByUri(0xFFFFF, uri.c_str());
        r.ok = true;
        r.message = "Launching " + item.title;
        sceKernelExitProcess(0);
        return r;
    }

    // Launch failed (e.g., running inside Vita3K where external title isn't installed): clean up
    if (cached_return_plugin_ == ReturnPluginStatus::VitaAutoLauncher) {
        sceIoRemove((std::string(kValDir) + "/launched").c_str());
    }
    r.ok = false;
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "Launch failed (0x%08X) - enable Mock Mode in Vita3K", static_cast<unsigned>(rc));
    r.message = buf;
    return r;
}

}  // namespace cocoon
