#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

struct SfoInfo {
    std::string title;
    std::string title_id;
    std::string app_ver;
    std::string category;
};

struct RetroPlaylistEntry {
    std::string path;
    std::string label;
    std::string core_path;
    std::string db_name;
};

// Clean-room binary PSF/SFO parser (works on raw param.sfo buffers or files).
bool parse_sfo_buffer(const uint8_t* data, size_t size, SfoInfo& out);
bool parse_sfo_file(const std::string& path, SfoInfo& out);

// Extract embedded PARAM.SFO from a PSP/PS1 EBOOT.PBP file.
bool parse_pbp_sfo(const std::string& pbp_path, SfoInfo& out);

// Parse RetroArch .lpl playlist (both modern JSON and legacy 6-line formats).
std::vector<RetroPlaylistEntry> parse_retroarch_playlist(const std::string& content);

// Build exact PS Vita launch URIs for Vita apps, RetroArch (RETROVITA), Emu4Vita++ (EMU4VPLUS),
// and standalone emulators (DaedalusX64, Flycast, DSVita, FAKE-08).
std::string build_vita_app_uri(const std::string& title_id);
std::string build_retroarch_uri(const std::string& core_self, const std::string& rom_path);
std::string build_emu4vita_uri(const std::string& core_name, const std::string& rom_path);
std::string build_standalone_emu_uri(LaunchBackend backend, const std::string& rom_path);
std::string build_game_launch_uri(const GameItem& item);
std::string url_encode_uri_param(const std::string& value);

// Recommend best Vita RetroArch core for a platform.
std::string default_retroarch_core(PlatformKind platform);

}  // namespace cocoon
