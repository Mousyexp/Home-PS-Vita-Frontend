#include "data/sfo_parser.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

namespace cocoon {

namespace {

uint16_t rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string json_extract_string(const std::string& obj, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    auto pos = obj.find(needle);
    if (pos == std::string::npos) return {};
    pos = obj.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = obj.find('"', pos + 1);
    if (pos == std::string::npos) return {};
    ++pos;
    std::string out;
    while (pos < obj.size()) {
        char c = obj[pos++];
        if (c == '\\' && pos < obj.size()) {
            char next = obj[pos++];
            if (next == '"' || next == '\\' || next == '/') out.push_back(next);
            else if (next == 'n') out.push_back('\n');
            else out.push_back(next);
        } else if (c == '"') {
            break;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

}  // namespace

bool parse_sfo_buffer(const uint8_t* data, size_t size, SfoInfo& out) {
    if (!data || size < 20) return false;
    if (data[0] != 0x00 || data[1] != 'P' || data[2] != 'S' || data[3] != 'F') return false;

    uint32_t key_table_off = rd32(data + 8);
    uint32_t data_table_off = rd32(data + 12);
    uint32_t count = rd32(data + 16);
    if (20u + static_cast<size_t>(count) * 16u > size) return false;
    if (key_table_off >= size || data_table_off >= size) return false;

    std::string stitle;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* ent = data + 20u + i * 16u;
        uint16_t k_off = rd16(ent + 0);
        uint16_t fmt   = rd16(ent + 2);
        uint32_t d_len = rd32(ent + 4);
        uint32_t d_off = rd32(ent + 12);

        size_t abs_k = static_cast<size_t>(key_table_off) + k_off;
        size_t abs_d = static_cast<size_t>(data_table_off) + d_off;
        if (abs_k >= size || abs_d >= size) continue;

        size_t max_k = size - abs_k;
        size_t klen = 0;
        while (klen < max_k && data[abs_k + klen] != 0) ++klen;
        std::string key(reinterpret_cast<const char*>(data + abs_k), klen);

        if (fmt == 0x0204 || fmt == 0x0004) {
            size_t avail = std::min(static_cast<size_t>(d_len), size - abs_d);
            size_t vlen = 0;
            while (vlen < avail && data[abs_d + vlen] != 0) ++vlen;
            std::string val(reinterpret_cast<const char*>(data + abs_d), vlen);
            // Flatten newlines in Vita multiline titles
            for (char& ch : val) {
                if (ch == '\n' || ch == '\r') ch = ' ';
            }
            if (key == "TITLE") out.title = val;
            else if (key == "STITLE") stitle = val;
            else if (key == "TITLE_ID") out.title_id = val;
            else if (key == "APP_VER") out.app_ver = val;
            else if (key == "CATEGORY") out.category = val;
        }
    }
    if (out.title.empty() && !stitle.empty()) out.title = stitle;
    return !out.title.empty() || !out.title_id.empty();
}

bool parse_sfo_file(const std::string& path, SfoInfo& out) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto sz = ifs.tellg();
    if (sz <= 0 || sz > 256 * 1024) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    return parse_sfo_buffer(buf.data(), buf.size(), out);
}

bool parse_pbp_sfo(const std::string& pbp_path, SfoInfo& out) {
    std::ifstream ifs(pbp_path, std::ios::binary);
    if (!ifs) return false;
    uint8_t hdr[40]{};
    if (!ifs.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
    if (hdr[0] != 0x00 || hdr[1] != 'P' || hdr[2] != 'B' || hdr[3] != 'P') return false;
    uint32_t sfo_off = rd32(hdr + 8);
    uint32_t icon_off = rd32(hdr + 12);
    if (icon_off <= sfo_off || icon_off - sfo_off > 256 * 1024) return false;

    std::vector<uint8_t> sfo(icon_off - sfo_off);
    ifs.seekg(static_cast<std::streamoff>(sfo_off), std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(sfo.data()), static_cast<std::streamsize>(sfo.size()))) {
        return false;
    }
    return parse_sfo_buffer(sfo.data(), sfo.size(), out);
}

std::vector<RetroPlaylistEntry> parse_retroarch_playlist(const std::string& content) {
    std::vector<RetroPlaylistEntry> entries;
    // Detect JSON format (first non-whitespace char is '{')
    size_t first = content.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return entries;

    if (content[first] == '{') {
        auto items_pos = content.find("\"items\"");
        if (items_pos == std::string::npos) return entries;
        auto arr_pos = content.find('[', items_pos);
        if (arr_pos == std::string::npos) return entries;

        size_t pos = arr_pos + 1;
        while (pos < content.size()) {
            auto obj_start = content.find('{', pos);
            if (obj_start == std::string::npos) break;
            // Find matching '}' respecting quotes
            bool in_str = false;
            int depth = 0;
            size_t obj_end = obj_start;
            for (; obj_end < content.size(); ++obj_end) {
                char c = content[obj_end];
                if (c == '\\' && in_str) { ++obj_end; continue; }
                if (c == '"') in_str = !in_str;
                else if (!in_str) {
                    if (c == '{') ++depth;
                    else if (c == '}' && --depth == 0) break;
                }
            }
            if (obj_end >= content.size()) break;
            std::string obj = content.substr(obj_start, obj_end - obj_start + 1);
            RetroPlaylistEntry e;
            e.path = json_extract_string(obj, "path");
            e.label = json_extract_string(obj, "label");
            e.core_path = json_extract_string(obj, "core_path");
            e.db_name = json_extract_string(obj, "db_name");
            if (!e.path.empty()) {
                if (e.label.empty()) e.label = e.path;
                entries.push_back(std::move(e));
            }
            pos = obj_end + 1;
        }
        return entries;
    }

    // Legacy 6-line RetroArch .lpl format
    std::istringstream iss(content);
    std::vector<std::string> lines;
    std::string ln;
    while (std::getline(iss, ln)) {
        if (!ln.empty() && ln.back() == '\r') ln.pop_back();
        lines.push_back(ln);
    }
    for (size_t i = 0; i + 5 < lines.size(); i += 6) {
        if (lines[i].empty()) continue;
        RetroPlaylistEntry e;
        e.path = lines[i];
        e.label = lines[i + 1].empty() ? lines[i] : lines[i + 1];
        e.core_path = lines[i + 2];
        e.db_name = lines[i + 5];
        entries.push_back(std::move(e));
    }
    return entries;
}

std::string url_encode_uri_param(const std::string& value) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() + 16);
    for (unsigned char c : value) {
        bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '-' || c == '_' || c == '.' || c == '~' || c == ':' || c == '/';
        if (!safe) {
            out.push_back('%');
            out.push_back(kHex[(c >> 4) & 0xF]);
            out.push_back(kHex[c & 0xF]);
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

std::string build_vita_app_uri(const std::string& title_id) {
    return "psgm:play?titleid=" + title_id;
}

std::string build_retroarch_uri(const std::string& core_self, const std::string& rom_path) {
    std::string core = core_self;
    if (core.find("app0:") != 0 && core.find(".self") == std::string::npos) {
        core = "app0:/" + core + ".self";
    }
    return "psgm:play?titleid=RETROVITA&param=" + core + "&param2=" + rom_path;
}

std::string build_emu4vita_uri(const std::string& core_name, const std::string& rom_path) {
    std::string core = core_name;
    if (core.rfind("eboot_", 0) == 0) core = core.substr(6);
    return "psgm:play?titleid=EMU4VPLUS&core=" + url_encode_uri_param(core) +
           "&rom=" + url_encode_uri_param(rom_path);
}

std::string build_standalone_emu_uri(LaunchBackend backend, const std::string& rom_path) {
    switch (backend) {
        case LaunchBackend::DaedalusX64:
            return "psgm:play?titleid=DEDALOX64&param=" + rom_path;
        case LaunchBackend::Flycast:
            return "psgm:play?titleid=FLYCASTDC&param=" + rom_path;
        case LaunchBackend::DSVita:
            return "psgm:play?titleid=DSVITA000&param=" + rom_path;
        case LaunchBackend::Fake08:
            return "psgm:play?titleid=FAKE00008&param=" + rom_path;
        case LaunchBackend::Azahar:
            return "psgm:play?titleid=AZAHARPSV&param=" + rom_path;
        default:
            return {};
    }
}

std::string build_game_launch_uri(const GameItem& item) {
    switch (item.backend) {
        case LaunchBackend::VitaApp:
        case LaunchBackend::AdrenalineBubble:
            return build_vita_app_uri(item.title_id);
        case LaunchBackend::RetroArch:
            return build_retroarch_uri(item.core_name.empty() ? default_retroarch_core(item.platform) : item.core_name,
                                       item.rom_path);
        case LaunchBackend::Emu4VitaPlus:
            return build_emu4vita_uri(item.core_name, item.rom_path);
        case LaunchBackend::DaedalusX64:
        case LaunchBackend::Flycast:
        case LaunchBackend::DSVita:
        case LaunchBackend::Fake08:
        case LaunchBackend::Azahar:
            return build_standalone_emu_uri(item.backend, item.rom_path);
        case LaunchBackend::AdrenalineAutorun:
            return build_vita_app_uri("PSPEMUCFW");
        default:
            return build_vita_app_uri(item.title_id);
    }
}

std::string default_retroarch_core(PlatformKind platform) {
    switch (platform) {
        case PlatformKind::Gba:     return "gpsp_libretro";
        case PlatformKind::GbGbc:   return "gambatte_libretro";
        case PlatformKind::Snes:    return "snes9x2005_libretro";
        case PlatformKind::Nes:     return "fceumm_libretro";
        case PlatformKind::Ps1:     return "pcsx_rearmed_libretro";
        case PlatformKind::N64:     return "mupen64plus_next_libretro";
        case PlatformKind::Genesis: return "genesis_plus_gx_libretro";
        default:                    return "gambatte_libretro";
    }
}

}  // namespace cocoon
