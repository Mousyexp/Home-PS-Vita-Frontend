#include "platform/vita_platform.hpp"

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include <psp2/avconfig.h>
#include <psp2/ctrl.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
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

bool load_wav_pcm_44100_stereo(const std::string& path, std::vector<int16_t>& out_pcm) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto sz = ifs.tellg();
    if (sz <= 44) return false;
    ifs.seekg(44, std::ios::beg);
    size_t bytes = static_cast<size_t>(sz) - 44;
    out_pcm.resize(bytes / sizeof(int16_t));
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out_pcm.data()),
                                      static_cast<std::streamsize>(bytes)));
}

}  // namespace

VitaPlatform::~VitaPlatform() { shutdown(); }

std::string VitaPlatform::data_root() const {
    return std::string("ux0:data/") + config::kDisplayName;
}

bool VitaPlatform::init() {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    SceAppUtilInitParam init_param{};
    SceAppUtilBootParam boot_param{};
    sceAppUtilInit(&init_param, &boot_param);

    int enter_btn = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &enter_btn) == 0) {
        enter_is_circle_ = (enter_btn == SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE);
    }

    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(data_root().c_str(), 0777);

    // Lightweight non-blocking SFX audio port (44.1 kHz stereo)
    audio_port_ = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, 512, 44100, SCE_AUDIO_OUT_MODE_STEREO);

    cached_return_plugin_ = detect_return_plugin();
    return true;
}

void VitaPlatform::shutdown() {
    if (audio_port_ >= 0) {
        sceAudioOutReleasePort(audio_port_);
        audio_port_ = -1;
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
    if (out.touch_down && prev_touch_down_) {
        out.touch_delta = {out.touch_pos.x - prev_touch_pos_.x, out.touch_pos.y - prev_touch_pos_.y};
    }
    prev_touch_down_ = out.touch_down;
    prev_touch_pos_ = out.touch_pos;
}

SystemTelemetry VitaPlatform::telemetry() {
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
    uint16_t out_u16[128]{};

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
    param.maxTextLength = 64;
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
    for (size_t i = 0; i < 128 && out_u16[i] != 0; ++i) {
        uint16_t ch = out_u16[i];
        if (ch >= 32 && ch < 127) ascii.push_back(static_cast<char>(ch));
    }
    out_text = std::move(ascii);
    return true;
}

std::string VitaPlatform::installed_runners_summary() {
    struct RunnerCheck { const char* tid; const char* name; };
    static constexpr RunnerCheck kRunners[] = {
        {"PSPEMUCFW", "Adrenaline"},
        {"RETROLNCR", "AdrBooter"},
        {"RETROVITA", "RetroArch"},
        {"EMU4VPLUS", "Emu4Vita++"},
        {"DEDALOX64", "DaedalusX64"},
        {"FLYCASTDC", "Flycast"},
        {"DSVITA000", "DSVita"},
        {"AZAHARPSV", "Azahar 3DS"},
        {"FAKE00008", "FAKE-08"},
    };
    std::string list;
    for (const auto& r : kRunners) {
        SceIoStat st{};
        std::string p = std::string("ux0:app/") + r.tid + "/eboot.bin";
        if (sceIoGetstat(p.c_str(), &st) >= 0) {
            if (!list.empty()) list += ", ";
            list += r.name;
        }
    }
    return list.empty() ? "None detected (Native Vita only)" : list;
}

void VitaPlatform::play_sfx(const std::string& sfx_name) {
    if (!sound_enabled_ || audio_port_ < 0) return;
    auto it = sfx_pcm_.find(sfx_name);
    if (it == sfx_pcm_.end()) {
        std::vector<int16_t> pcm;
        if (!load_wav_pcm_44100_stereo(asset_root() + "/audio/sfx/" + sfx_name + ".wav", pcm)) {
            return;
        }
        // Keep short burst (max 2048 stereo frames) so synchronous playback never stalls UI
        if (pcm.size() > 2048 * 2) pcm.resize(2048 * 2);
        it = sfx_pcm_.emplace(sfx_name, std::move(pcm)).first;
    }
    if (it->second.size() >= 1024) {
        sceAudioOutOutput(audio_port_, it->second.data());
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
            // Prefer Adrenaline Bubble Booter (RETROLNCR/data/boot.bin) when installed for true bubble-less boot
            AdrenalineBootConfig bcfg;
            bcfg.rom_path = item.rom_path;
            if (write_adrenaline_boot_bin("ux0:app/RETROLNCR/data", bcfg)) {
                target_tid = "RETROLNCR";
                uri = build_vita_app_uri("RETROLNCR");
            } else {
                target_tid = "PSPEMUCFW";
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
