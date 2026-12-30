#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

struct CleanedRomName {
    std::string stem_no_ext;    // Exact filename without extension, e.g. "Metroid Fusion (USA)"
    std::string display_title;  // Cleaned No-Intro title, e.g. "Metroid Fusion"
    std::string region_tag;     // Extracted parenthesized metadata, e.g. "USA"
};

struct RomSystemSpec {
    PlatformKind platform = PlatformKind::Other;
    std::string short_key;           // e.g. "gba", "snes", "ps1"
    std::string retroflow_folder;    // e.g. "Nintendo - Game Boy Advance"
    std::string native_extra_dir;    // e.g. "ux0:data/dsvita" for NDS
    std::vector<std::string> allowed_exts;  // lowercase with leading dot, e.g. ".gba"
    int scan_depth = 0;              // 0 = top level, 1 = one subfolder deep (disc systems)
    LaunchBackend default_backend = LaunchBackend::RetroArch;
    std::string default_core;
    std::string default_title_id;
    std::string placeholder_tag;     // e.g. "gba_violet"
    Color accent_color = Color::from_hex(0x4F8EF7);
};

struct RomScanConfig {
    std::string adrenaline_partition = "ux0:";  // ux0:, uma0:, ur0:, imc0:, xmc0:
    bool scan_retroflow_dirs = true;
    bool scan_retroarch_playlists = true;
    std::unordered_map<int, std::string> custom_rom_dirs;  // PlatformKind int -> directory path
};

struct ScannedRomFile {
    std::string full_path;
    std::string filename;
    bool in_subfolder = false;
};

// Strip extension and No-Intro/Redump (Region)/[!] tags into a clean title + region metadata.
CleanedRomName clean_rom_filename(const std::string& filename);

// Returns true for hidden files, OS junk, save/state files, and BIOS binaries (preserving bioship*).
bool is_excluded_rom_file(const std::string& filename);

// All retro systems scanned directly from ROM folders (compatible with RetroFlow & standard ux0:roms/).
const std::vector<RomSystemSpec>& default_rom_system_specs();

// Scan a directory up to max_depth applying exclusions, extension whitelist, and .bin/.cue deduplication.
std::vector<ScannedRomFile> scan_rom_directory(const std::string& dir_path,
                                               int max_depth,
                                               const std::vector<std::string>& allowed_exts);

// Locate matching local cover or background PNG by TitleID, exact stem, or cleaned No-Intro title.
std::string find_matching_art(const std::vector<std::string>& search_dirs,
                              const std::string& stem_no_ext,
                              const std::string& clean_title,
                              const std::string& title_id = "");

// Load/save user ROM directory overrides & Adrenaline partition (<data_root>/rom_dirs.ini).
RomScanConfig load_rom_scan_config(const std::string& data_root);
bool save_rom_scan_config(const std::string& data_root, const RomScanConfig& cfg);

// Supported Vita storage partitions for Adrenaline PSP/PS1 libraries.
const std::vector<std::string>& supported_vita_partitions();

}  // namespace cocoon
