#include "data/rom_scanner.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unordered_set>

namespace cocoon {

namespace fs = std::filesystem;

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_spaces(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string lowercase_ext(const std::string& filename) {
    auto dot = filename.rfind('.');
    if (dot == std::string::npos || dot == 0) return {};
    return to_lower_ascii(filename.substr(dot));
}

}  // namespace

CleanedRomName clean_rom_filename(const std::string& filename) {
    CleanedRomName out;
    // Strip directory prefix if passed a full path
    auto slash = filename.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? filename : filename.substr(slash + 1);

    // Handle double extension ".p8.png" for PICO-8 carts cleanly
    std::string lower_base = to_lower_ascii(base);
    if (lower_base.size() > 7 && lower_base.ends_with(".p8.png")) {
        out.stem_no_ext = base.substr(0, base.size() - 7);
    } else {
        auto dot = base.rfind('.');
        out.stem_no_ext = (dot != std::string::npos && dot > 0) ? base.substr(0, dot) : base;
    }

    // Parse out (...) region/revision tags and [...] verification/dump tags
    std::string clean;
    std::string regions;
    int paren_depth = 0;
    int bracket_depth = 0;
    std::string cur_paren;
    for (char c : out.stem_no_ext) {
        if (c == '(' && bracket_depth == 0) {
            if (paren_depth == 0) cur_paren.clear();
            ++paren_depth;
        } else if (c == ')' && paren_depth > 0 && bracket_depth == 0) {
            --paren_depth;
            if (paren_depth == 0) {
                std::string tag = trim_spaces(cur_paren);
                if (!tag.empty()) {
                    if (!regions.empty()) regions += ", ";
                    regions += tag;
                }
            }
        } else if (c == '[' && paren_depth == 0) {
            ++bracket_depth;
        } else if (c == ']' && bracket_depth > 0 && paren_depth == 0) {
            --bracket_depth;
        } else if (paren_depth > 0) {
            cur_paren.push_back(c);
        } else if (bracket_depth == 0) {
            clean.push_back(c);
        }
    }

    // Collapse repeated spaces and trim
    std::string collapsed;
    bool prev_space = false;
    for (char c : clean) {
        bool sp = std::isspace(static_cast<unsigned char>(c)) != 0;
        if (sp) {
            if (!prev_space && !collapsed.empty()) collapsed.push_back(' ');
            prev_space = true;
        } else {
            collapsed.push_back(c);
            prev_space = false;
        }
    }
    out.display_title = trim_spaces(collapsed);
    if (out.display_title.empty()) out.display_title = out.stem_no_ext;
    out.region_tag = regions;
    return out;
}

bool is_excluded_rom_file(const std::string& filename) {
    if (filename.empty()) return true;
    if (filename[0] == '.') return true;  // .DS_Store, ._AppleDouble, hidden files

    std::string low = to_lower_ascii(filename);
    if (low == "thumbs.db" || low == "ds_store" || low == "desktop.ini") return true;

    // Exclude BIOS binaries while keeping games like Bio-Ship Paladin (bioship.zip)
    if (low.find("bios") != std::string::npos && !low.starts_with("bioship")) return true;

    static const std::unordered_set<std::string> kExcludedExts = {
        ".sav", ".srm", ".eep", ".fla", ".rtc", ".dsv",
        ".st0", ".st1", ".st2", ".st3", ".st4", ".st5", ".st6", ".st7", ".st8", ".st9",
        ".sta", ".state", ".sgm", ".sr0", ".ss0", ".ss1", ".ss2", ".sv0", ".sv1",
        ".qs0", ".qs1", ".qs2", ".bsv", ".mpk", ".sra",
        ".mcr", ".mem", ".mc", ".mcd", ".vmp", ".vmu", ".vms", ".dci",
        ".nv", ".nvm", ".nvram", ".hi", ".sna", ".szx", ".replay", ".cfg",
        ".txt", ".nfo", ".md", ".ini", ".log", ".jpg", ".jpeg", ".bmp",
    };

    // Allow PICO-8 ".p8.png" cartridges while excluding normal ".png" images
    if (low.ends_with(".png") && !low.ends_with(".p8.png")) return true;

    std::string ext = lowercase_ext(low);
    return !ext.empty() && kExcludedExts.count(ext) > 0;
}

const std::vector<RomSystemSpec>& default_rom_system_specs() {
    static const std::vector<RomSystemSpec> kSpecs = {
        {
            PlatformKind::Ps1, "ps1", "Sony - PlayStation - RetroArch", "",
            {".chd", ".pbp", ".cue", ".m3u", ".ccd", ".img", ".iso"},
            1, LaunchBackend::RetroArch, "pcsx_rearmed_libretro", "RETROVITA",
            "ps1_amber", Color::from_hex(0xE68A4C),
        },
        {
            PlatformKind::Gba, "gba", "Nintendo - Game Boy Advance", "",
            {".gba", ".zip", ".7z"},
            0, LaunchBackend::RetroArch, "gpsp_libretro", "RETROVITA",
            "gba_violet", Color::from_hex(0x9E6CF2),
        },
        {
            PlatformKind::GbGbc, "gbc", "Nintendo - Game Boy Color", "",
            {".gb", ".gbc", ".zip", ".7z"},
            0, LaunchBackend::RetroArch, "gambatte_libretro", "RETROVITA",
            "gba_violet", Color::from_hex(0x7B6CE8),
        },
        {
            PlatformKind::Snes, "snes", "Nintendo - Super Nintendo Entertainment System", "",
            {".sfc", ".smc", ".fig", ".swc", ".zip", ".7z"},
            0, LaunchBackend::RetroArch, "snes9x2005_libretro", "RETROVITA",
            "snes_coral", Color::from_hex(0xE6648A),
        },
        {
            PlatformKind::Nes, "nes", "Nintendo - Nintendo Entertainment System", "",
            {".nes", ".fds", ".unf", ".zip", ".7z"},
            0, LaunchBackend::RetroArch, "fceumm_libretro", "RETROVITA",
            "nes_mint", Color::from_hex(0x48C2A8),
        },
        {
            PlatformKind::N64, "n64", "Nintendo - Nintendo 64", "ux0:data/DaedalusX64/Roms",
            {".n64", ".z64", ".v64", ".zip"},
            0, LaunchBackend::DaedalusX64, "", "DEDALOX64",
            "n64_gold", Color::from_hex(0xE6B84C),
        },
        {
            PlatformKind::Genesis, "md", "Sega - Mega Drive - Genesis", "",
            {".md", ".gen", ".smd", ".sms", ".gg", ".32x", ".chd", ".cue", ".zip"},
            1, LaunchBackend::RetroArch, "genesis_plus_gx_libretro", "RETROVITA",
            "vita_blue", Color::from_hex(0x4F8EF7),
        },
        {
            PlatformKind::Nds, "nds", "Nintendo - Nintendo DS", "ux0:data/dsvita",
            {".nds", ".zip"},
            1, LaunchBackend::DSVita, "", "DSVITA000",
            "psp_slate", Color::from_hex(0x6D82B8),
        },
        {
            PlatformKind::N3ds, "3ds", "Nintendo - Nintendo 3DS", "ux0:data/azahar/roms",
            {".3ds", ".cci", ".cxi", ".app"},
            1, LaunchBackend::Azahar, "", "AZAHARPSV",
            "snes_coral", Color::from_hex(0xFF5D73),
        },
        {
            PlatformKind::Dreamcast, "dc", "Sega - Dreamcast", "",
            {".cdi", ".gdi", ".chd"},
            1, LaunchBackend::Flycast, "", "FLYCASTDC",
            "ps1_amber", Color::from_hex(0xE6784C),
        },
        {
            PlatformKind::Pico8, "pico8", "Lexaloffle Games - Pico-8", "ux0:data/fake08",
            {".p8", ".p8.png"},
            1, LaunchBackend::Fake08, "", "FAKE00008",
            "snes_coral", Color::from_hex(0xF26A8D),
        },
    };
    return kSpecs;
}

std::vector<ScannedRomFile> scan_rom_directory(const std::string& dir_path,
                                               int max_depth,
                                               const std::vector<std::string>& allowed_exts) {
    std::vector<ScannedRomFile> out;
    std::error_code ec;
    if (dir_path.empty() || !fs::exists(dir_path, ec) || !fs::is_directory(dir_path, ec)) {
        return out;
    }

    auto matches_allowed = [&](const std::string& name) -> bool {
        if (allowed_exts.empty()) return true;
        std::string low = to_lower_ascii(name);
        for (const auto& ext : allowed_exts) {
            if (low.size() > ext.size() && low.ends_with(ext)) return true;
        }
        return false;
    };

    auto walk = [&](auto& self, const fs::path& cur, int depth) -> void {
        if (depth > max_depth) return;
        std::vector<fs::directory_entry> entries;
        for (const auto& entry : fs::directory_iterator(cur, ec)) {
            if (ec) break;
            entries.push_back(entry);
        }

        // Check whether this folder contains a .cue or .m3u so we don't list individual .bin tracks
        bool has_disc_sheet = false;
        for (const auto& entry : entries) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = lowercase_ext(entry.path().filename().string());
            if (ext == ".cue" || ext == ".m3u") {
                has_disc_sheet = true;
                break;
            }
        }

        for (const auto& entry : entries) {
            std::string name = entry.path().filename().string();
            if (name.empty() || name[0] == '.') continue;

            if (entry.is_directory(ec)) {
                if (depth < max_depth) {
                    self(self, entry.path(), depth + 1);
                }
            } else if (entry.is_regular_file(ec)) {
                if (is_excluded_rom_file(name)) continue;
                if (has_disc_sheet && lowercase_ext(name) == ".bin") continue;
                if (!matches_allowed(name)) continue;

                ScannedRomFile rf;
                rf.full_path = entry.path().string();
                rf.filename = name;
                rf.in_subfolder = (depth > 0);
                out.push_back(std::move(rf));
            }
        }
    };

    walk(walk, fs::path(dir_path), 0);
    std::sort(out.begin(), out.end(), [](const ScannedRomFile& a, const ScannedRomFile& b) {
        return to_lower_ascii(a.filename) < to_lower_ascii(b.filename);
    });
    return out;
}

std::string find_matching_art(const std::vector<std::string>& search_dirs,
                              const std::string& stem_no_ext,
                              const std::string& clean_title,
                              const std::string& title_id) {
    std::error_code ec;
    std::vector<std::string> candidates;
    if (!title_id.empty()) candidates.push_back(title_id);
    if (!stem_no_ext.empty()) candidates.push_back(stem_no_ext);
    if (!clean_title.empty() && clean_title != stem_no_ext) candidates.push_back(clean_title);

    for (const auto& dir : search_dirs) {
        if (dir.empty() || !fs::exists(dir, ec)) continue;
        for (const auto& stem : candidates) {
            std::string p = dir + "/" + stem + ".png";
            if (fs::exists(p, ec)) return p;
        }
    }
    return {};
}

const std::vector<std::string>& supported_vita_partitions() {
    static const std::vector<std::string> kParts = {"ux0:", "uma0:", "ur0:", "imc0:", "xmc0:"};
    return kParts;
}

RomScanConfig load_rom_scan_config(const std::string& data_root) {
    RomScanConfig cfg;
    std::ifstream ifs(data_root + "/rom_dirs.ini");
    if (!ifs) return cfg;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_spaces(line.substr(0, eq));
        std::string val = trim_spaces(line.substr(eq + 1));
        if (key == "adrenaline_partition" && !val.empty()) {
            cfg.adrenaline_partition = val;
        } else if (key == "scan_retroflow_dirs") {
            cfg.scan_retroflow_dirs = (val == "1" || val == "true");
        } else if (key == "scan_retroarch_playlists") {
            cfg.scan_retroarch_playlists = (val == "1" || val == "true");
        } else if (key.starts_with("dir_")) {
            std::string short_key = key.substr(4);
            for (const auto& spec : default_rom_system_specs()) {
                if (spec.short_key == short_key && !val.empty()) {
                    cfg.custom_rom_dirs[static_cast<int>(spec.platform)] = val;
                    break;
                }
            }
        }
    }
    return cfg;
}

bool save_rom_scan_config(const std::string& data_root, const RomScanConfig& cfg) {
    std::error_code ec;
    fs::create_directories(data_root, ec);
    const std::string tmp = data_root + "/rom_dirs.ini.tmp";
    const std::string dst = data_root + "/rom_dirs.ini";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs << "# Cocoon Vita ROM Scan Configuration (compatible with RetroFlow directories)\n";
    ofs << "adrenaline_partition=" << cfg.adrenaline_partition << "\n";
    ofs << "scan_retroflow_dirs=" << (cfg.scan_retroflow_dirs ? "1" : "0") << "\n";
    ofs << "scan_retroarch_playlists=" << (cfg.scan_retroarch_playlists ? "1" : "0") << "\n";
    for (const auto& spec : default_rom_system_specs()) {
        auto it = cfg.custom_rom_dirs.find(static_cast<int>(spec.platform));
        if (it != cfg.custom_rom_dirs.end() && !it->second.empty()) {
            ofs << "dir_" << spec.short_key << "=" << it->second << "\n";
        }
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

}  // namespace cocoon
