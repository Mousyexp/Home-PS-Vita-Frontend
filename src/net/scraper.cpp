#include "net/scraper.hpp"

#include <zlib.h>
#include "net/picojson.h"
#ifdef __vita__
#include <webp/demux.h>
#include "render/image_loader.hpp"
#endif

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <unordered_set>

#include "net/http_client.hpp"

#ifdef __vita__
#include <psp2/io/stat.h>
#endif

namespace cocoon {

namespace {

constexpr const char* kIgdbProxyUrl     = "https://cocoon-igdb-proxy.smokingteargas.workers.dev";
constexpr const char* kIgdbImageBase    = "https://images.igdb.com/igdb/image/upload/";
constexpr const char* kLaunchBoxZipUrl  = "https://gamesdb.launchbox-app.com/Metadata.zip";
constexpr const char* kLaunchBoxImgBase = "https://images.launchbox-app.com/";

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string trim_ws(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string sanitize_tsv_field(std::string s) {
    for (char& c : s) {
        if (c == '\t' || c == '\r' || c == '\n') c = ' ';
    }
    return s;
}

std::string safe_filename_id(const std::string& id) {
    std::string out;
    out.reserve(id.size());
    for (char c : id) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-') {
            out.push_back(c);
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "game";
    if (out.size() > 64) out.resize(64);
    return out;
}

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20) out.push_back(c);
                break;
        }
    }
    return out;
}

// Lightweight JSON string extractor starting at a given position.
bool extract_json_string_at(const std::string& json, size_t pos, std::string& out, size_t* end_pos = nullptr) {
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '"') {
            if (end_pos) *end_pos = pos;
            return true;
        }
        if (c == '\\' && pos < json.size()) {
            char esc = json[pos++];
            switch (esc) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'n':  out.push_back(' '); break;
                case 'r':  break;
                case 't':  out.push_back(' '); break;
                case 'u':
                    if (pos + 4 <= json.size()) {
                        unsigned int code = 0;
                        std::sscanf(json.substr(pos, 4).c_str(), "%x", &code);
                        pos += 4;
                        if (code >= 0x20 && code < 0x7F) out.push_back(static_cast<char>(code));
                        else if (code == 0x2019 || code == 0x2018) out.push_back('\'');
                        else if (code == 0x201C || code == 0x201D) out.push_back('"');
                        else if (code == 0x2013 || code == 0x2014) out.push_back('-');
                        else out.push_back(' ');
                    }
                    break;
                default:
                    out.push_back(esc);
                    break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

bool find_json_field_str(const std::string& json, const std::string& key, std::string& out, size_t start_pos = 0) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle, start_pos);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ':')) ++pos;
    return extract_json_string_at(json, pos, out);
}

bool find_json_field_int(const std::string& json, const std::string& key, int64_t& out, size_t start_pos = 0) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle, start_pos);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < json.size() && (std::isspace(static_cast<unsigned char>(json[pos])) || json[pos] == ':')) ++pos;
    if (pos >= json.size() || (!std::isdigit(static_cast<unsigned char>(json[pos])) && json[pos] != '-')) return false;
    out = std::strtoll(json.c_str() + pos, nullptr, 10);
    return true;
}

std::string find_nested_image_id(const std::string& json, const std::string& section_key) {
    std::string needle = "\"" + section_key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos += needle.size();
    // Bounded search inside the next ~400 chars for "imageId" or "image_id"
    size_t limit = std::min(json.size(), pos + 512);
    std::string sub = json.substr(pos, limit - pos);
    // Stop if null
    size_t colon = sub.find(':');
    if (colon != std::string::npos) {
        size_t v = colon + 1;
        while (v < sub.size() && std::isspace(static_cast<unsigned char>(sub[v]))) ++v;
        if (sub.compare(v, 4, "null") == 0) return {};
        // Direct string case: "cover": "co1234"
        if (v < sub.size() && sub[v] == '"') {
            std::string direct;
            if (extract_json_string_at(sub, v, direct)) return direct;
        }
    }
    std::string img_id;
    if (find_json_field_str(sub, "imageId", img_id)) return img_id;
    if (find_json_field_str(sub, "image_id", img_id)) return img_id;
    return {};
}

std::string xml_unescape(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '&') {
            if (s.compare(i, 5, "&amp;") == 0) { out.push_back('&'); i += 4; continue; }
            if (s.compare(i, 4, "&lt;") == 0) { out.push_back('<'); i += 3; continue; }
            if (s.compare(i, 4, "&gt;") == 0) { out.push_back('>'); i += 3; continue; }
            if (s.compare(i, 6, "&quot;") == 0) { out.push_back('"'); i += 5; continue; }
            if (s.compare(i, 6, "&apos;") == 0) { out.push_back('\''); i += 5; continue; }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string extract_xml_tag(const std::string& block, const char* tag) {
    std::string open = std::string("<") + tag + ">";
    std::string close = std::string("</") + tag + ">";
    size_t a = block.find(open);
    if (a == std::string::npos) return {};
    a += open.size();
    size_t b = block.find(close, a);
    if (b == std::string::npos) return {};
    return trim_ws(xml_unescape(block.substr(a, b - a)));
}

int region_priority_score(const std::string& region) {
    std::string r = to_lower_ascii(region);
    if (r.find("north america") != std::string::npos || r.find("united states") != std::string::npos) return 100;
    if (r == "world" || r.find("europe") != std::string::npos || r.find("united kingdom") != std::string::npos) return 80;
    if (r.empty()) return 60;
    if (r.find("japan") != std::string::npos) return 50;
    return 30;
}

std::string url_encode_path(const std::string& rel) {
    std::string out;
    out.reserve(rel.size() + 16);
    for (unsigned char c : rel) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else {
            char hex[4];
            std::snprintf(hex, sizeof(hex), "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

bool file_nonempty(const std::string& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fclose(fp);
    return sz > 128;
}

void ensure_dir_path(const std::string& dir) {
#ifdef __vita__
    size_t pos = dir.find(':');
    size_t start = (pos != std::string::npos) ? pos + 1 : 0;
    for (size_t i = start + 1; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == '/') {
            std::string sub = dir.substr(0, i);
            if (!sub.empty()) sceIoMkdir(sub.c_str(), 0777);
        }
    }
#else
    (void)dir;
#endif
}

bool is_supported_launchbox_platform(const std::string& p) {
    static const std::unordered_set<std::string> kSupported = {
        "Sony Playstation Vita",
        "Sony PSP",
        "Sony Playstation",
        "Nintendo DS",
        "Nintendo 3DS",
        "Nintendo Game Boy Advance",
        "Nintendo Game Boy Color",
        "Nintendo Game Boy",
        "Super Nintendo Entertainment System",
        "Nintendo Entertainment System",
        "Nintendo 64",
        "Sega Genesis",
        "Sega Dreamcast",
        "PICO-8",
    };
    return kSupported.count(p) > 0;
}

// Stream-parse Metadata.xml directly out of LaunchBox's Metadata.zip with <2 MB RAM!
bool stream_parse_launchbox_zip(const std::string& zip_path,
                                const std::string& out_tsv_path,
                                std::atomic<float>* progress_out,
                                const std::atomic<bool>* cancel_flag,
                                std::string* status_out) {
    FILE* fp = std::fopen(zip_path.c_str(), "rb");
    if (!fp) {
        if (status_out) *status_out = "Could not open Metadata.zip";
        return false;
    }

    // Locate Metadata.xml entry in ZIP local file headers
    uint16_t method = 0;
    uint32_t comp_size = 0;
    uint32_t uncomp_size = 0;
    bool found_xml = false;

    for (int entry_idx = 0; entry_idx < 64; ++entry_idx) {
        uint8_t hdr[30]{};
        if (std::fread(hdr, 1, 30, fp) != 30) break;
        uint32_t sig = hdr[0] | (hdr[1] << 8) | (hdr[2] << 16) | (hdr[3] << 24);
        if (sig != 0x04034B50) break;
        method = static_cast<uint16_t>(hdr[8] | (hdr[9] << 8));
        comp_size = hdr[18] | (hdr[19] << 8) | (hdr[20] << 16) | (hdr[21] << 24);
        uncomp_size = hdr[22] | (hdr[23] << 8) | (hdr[24] << 16) | (hdr[25] << 24);
        uint16_t fname_len = static_cast<uint16_t>(hdr[26] | (hdr[27] << 8));
        uint16_t extra_len = static_cast<uint16_t>(hdr[28] | (hdr[29] << 8));
        std::string fname(fname_len, '\0');
        if (fname_len > 0 && std::fread(fname.data(), 1, fname_len, fp) != fname_len) break;
        if (extra_len > 0) std::fseek(fp, extra_len, SEEK_CUR);
        if (fname == "Metadata.xml" || (fname.size() >= 13 && fname.substr(fname.size() - 13) == "/Metadata.xml")) {
            found_xml = true;
            break;
        }
        std::fseek(fp, static_cast<long>(comp_size), SEEK_CUR);
    }

    if (!found_xml || (method != 8 && method != 0)) {
        std::fclose(fp);
        if (status_out) *status_out = "Metadata.xml not found in Metadata.zip";
        return false;
    }

    z_stream zs{};
    bool use_inflate = (method == 8);
    if (use_inflate && inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        std::fclose(fp);
        if (status_out) *status_out = "zlib inflateInit2 failed";
        return false;
    }

    std::unordered_map<std::string, LaunchBoxEntry> by_id;
    std::unordered_map<std::string, int> box_score;
    std::unordered_map<std::string, int> fanart_score;
    std::unordered_map<std::string, int> banner_score;
    std::unordered_map<std::string, int> logo_score;
    std::unordered_map<std::string, int> ss_score;

    std::vector<uint8_t> in_buf(65536);
    std::vector<uint8_t> out_buf(65536);
    std::string xml_buf;
    xml_buf.reserve(256 * 1024);

    size_t total_out_bytes = 0;
    uint32_t comp_remaining = comp_size;

    auto process_xml_buffer = [&]() {
        // Process complete <Game>...</Game> and <GameImage>...</GameImage> blocks
        for (;;) {
            size_t g_pos = xml_buf.find("<Game>");
            size_t gi_pos = xml_buf.find("<GameImage>");
            if (g_pos == std::string::npos && gi_pos == std::string::npos) {
                // Keep only tail (in case tag is split across chunk boundary)
                if (xml_buf.size() > 64) {
                    xml_buf.erase(0, xml_buf.size() - 64);
                }
                break;
            }
            bool is_game = (g_pos != std::string::npos && (gi_pos == std::string::npos || g_pos < gi_pos));
            if (is_game) {
                size_t end_pos = xml_buf.find("</Game>", g_pos);
                if (end_pos == std::string::npos) {
                    if (g_pos > 0) xml_buf.erase(0, g_pos);
                    break;
                }
                std::string blk = xml_buf.substr(g_pos, end_pos - g_pos + 7);
                xml_buf.erase(0, end_pos + 7);

                std::string plat = extract_xml_tag(blk, "Platform");
                if (is_supported_launchbox_platform(plat)) {
                    std::string db_id = extract_xml_tag(blk, "DatabaseID");
                    std::string name = extract_xml_tag(blk, "Name");
                    if (!db_id.empty() && !name.empty()) {
                        LaunchBoxEntry e;
                        e.db_id = db_id;
                        e.platform = plat;
                        e.display_name = name;
                        e.norm_name = normalize_match_key(name);
                        e.genre = extract_xml_tag(blk, "Genres");
                        e.developer = extract_xml_tag(blk, "Developer");
                        e.publisher = extract_xml_tag(blk, "Publisher");
                        std::string rdate = extract_xml_tag(blk, "ReleaseDate");
                        if (rdate.size() >= 4) e.release_year = rdate.substr(0, 4);
                        else e.release_year = extract_xml_tag(blk, "ReleaseYear");
                        e.overview = extract_xml_tag(blk, "Overview");
                        if (e.overview.size() > 360) e.overview = e.overview.substr(0, 357) + "...";
                        by_id[db_id] = std::move(e);
                    }
                }
            } else {
                size_t end_pos = xml_buf.find("</GameImage>", gi_pos);
                if (end_pos == std::string::npos) {
                    if (gi_pos > 0) xml_buf.erase(0, gi_pos);
                    break;
                }
                std::string blk = xml_buf.substr(gi_pos, end_pos - gi_pos + 12);
                xml_buf.erase(0, end_pos + 12);

                std::string db_id = extract_xml_tag(blk, "DatabaseID");
                auto it = by_id.find(db_id);
                if (it != by_id.end()) {
                    std::string type = extract_xml_tag(blk, "Type");
                    std::string fname = extract_xml_tag(blk, "FileName");
                    std::string reg = extract_xml_tag(blk, "Region");
                    if (!fname.empty()) {
                        int rscore = region_priority_score(reg);
                        if (type == "Box - Front" || type == "Fanart - Box - Front") {
                            int sc = rscore + (type == "Box - Front" ? 20 : 0);
                            if (sc > box_score[db_id]) {
                                box_score[db_id] = sc;
                                it->second.box_front_file = fname;
                            }
                        } else if (type == "Fanart - Background") {
                            int sc = rscore + 20;
                            if (sc > fanart_score[db_id]) {
                                fanart_score[db_id] = sc;
                                it->second.fanart_bg_file = fname;
                            }
                        } else if (type == "Banner") {
                            if (rscore > banner_score[db_id]) {
                                banner_score[db_id] = rscore;
                                it->second.banner_file = fname;
                            }
                        } else if (type == "Clear Logo") {
                            if (rscore > logo_score[db_id]) {
                                logo_score[db_id] = rscore;
                                it->second.clear_logo_file = fname;
                            }
                        } else if (type == "Screenshot - Gameplay" || type == "Screenshot - Game Title") {
                            int sc = rscore + (type == "Screenshot - Gameplay" ? 10 : 0);
                            if (sc > ss_score[db_id]) {
                                ss_score[db_id] = sc;
                                it->second.screenshot_file = fname;
                            }
                        }
                    }
                }
            }
        }
    };

    bool aborted = false;
    bool stream_done = false;
    while (!stream_done && !aborted) {
        if (cancel_flag && cancel_flag->load()) {
            aborted = true;
            break;
        }
        size_t want = in_buf.size();
        if (comp_size > 0 && want > comp_remaining) want = comp_remaining;
        if (want == 0) break;
        size_t nread = std::fread(in_buf.data(), 1, want, fp);
        if (nread == 0) break;
        if (comp_size > 0) comp_remaining -= static_cast<uint32_t>(nread);

        if (!use_inflate) {
            xml_buf.append(reinterpret_cast<const char*>(in_buf.data()), nread);
            total_out_bytes += nread;
            process_xml_buffer();
        } else {
            zs.next_in = in_buf.data();
            zs.avail_in = static_cast<uInt>(nread);
            while (zs.avail_in > 0) {
                zs.next_out = out_buf.data();
                zs.avail_out = static_cast<uInt>(out_buf.size());
                int ret = inflate(&zs, Z_NO_FLUSH);
                size_t produced = out_buf.size() - zs.avail_out;
                if (produced > 0) {
                    xml_buf.append(reinterpret_cast<const char*>(out_buf.data()), produced);
                    total_out_bytes += produced;
                    process_xml_buffer();
                }
                if (ret == Z_STREAM_END) {
                    stream_done = true;
                    break;
                }
                if (ret != Z_OK && ret != Z_BUF_ERROR) {
                    aborted = true;
                    break;
                }
            }
        }

        if (progress_out && uncomp_size > 0) {
            float p = std::clamp(static_cast<float>(total_out_bytes) / static_cast<float>(uncomp_size), 0.0f, 1.0f);
            progress_out->store(0.50f + p * 0.48f);
        }
    }

    if (use_inflate) inflateEnd(&zs);
    std::fclose(fp);
    if (aborted || by_id.empty()) {
        if (status_out && !aborted) *status_out = "LaunchBox XML produced 0 matching games";
        return false;
    }

    // Write compact TSV index atomically
    std::string tmp_path = out_tsv_path + ".tmp";
    std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs << "#COCOON_LAUNCHBOX_INDEX_V1\n";
    for (const auto& kv : by_id) {
        const auto& e = kv.second;
        ofs << sanitize_tsv_field(e.db_id) << '\t'
            << sanitize_tsv_field(e.platform) << '\t'
            << sanitize_tsv_field(e.norm_name) << '\t'
            << sanitize_tsv_field(e.display_name) << '\t'
            << sanitize_tsv_field(e.release_year) << '\t'
            << sanitize_tsv_field(e.developer) << '\t'
            << sanitize_tsv_field(e.publisher) << '\t'
            << sanitize_tsv_field(e.box_front_file) << '\t'
            << sanitize_tsv_field(e.fanart_bg_file) << '\t'
            << sanitize_tsv_field(e.banner_file) << '\t'
            << sanitize_tsv_field(e.clear_logo_file) << '\t'
            << sanitize_tsv_field(e.screenshot_file) << '\t'
            << sanitize_tsv_field(e.overview) << '\t' << sanitize_tsv_field(e.genre) << '\n';
    }
    ofs.close();
    std::remove(out_tsv_path.c_str());
    bool ok = (std::rename(tmp_path.c_str(), out_tsv_path.c_str()) == 0);
    if (ok && progress_out) progress_out->store(1.0f);
    if (ok && status_out) {
        *status_out = "LaunchBox DB ready (" + std::to_string(by_id.size()) + " games indexed)";
    }
    return ok;
}

#include "iidb.inc"
}  // namespace

std::string clean_game_title_for_scrape(const std::string& raw_title) {
    std::string s = raw_title;
    // Strip known ROM extensions
    static const char* kExts[] = {
        ".iso", ".cso", ".pbp", ".chd", ".bin", ".cue", ".m3u",
        ".nds", ".3ds", ".cia", ".cci", ".gba", ".gbc", ".gb",
        ".sfc", ".smc", ".nes", ".z64", ".n64", ".v64", ".md", ".gen",
        ".cdi", ".gdi", ".zip", ".7z", ".vpk", ".p8", ".png"
    };
    std::string low = to_lower_ascii(s);
    for (const char* ext : kExts) {
        size_t elen = std::strlen(ext);
        if (low.size() > elen && low.compare(low.size() - elen, elen, ext) == 0) {
            s.resize(s.size() - elen);
            break;
        }
    }

    // Strip UTF-8 trademark/registered/copyright symbols common in PS Vita PARAM.SFO titles
    auto strip_seq = [&](const char* seq) {
        size_t slen = std::strlen(seq);
        size_t pos = 0;
        while ((pos = s.find(seq, pos)) != std::string::npos) {
            s.erase(pos, slen);
        }
    };
    strip_seq("\xE2\x84\xA2");  // ™
    strip_seq("\xC2\xAE");      // ®
    strip_seq("\xC2\xA9");      // ©

    // Remove parenthesized & bracketed tags: (USA), (Europe), [b1], (Rev 1), etc.
    std::string out;
    out.reserve(s.size());
    int paren_depth = 0;
    int bracket_depth = 0;
    for (char c : s) {
        if (c == '(') { ++paren_depth; continue; }
        if (c == ')') { if (paren_depth > 0) --paren_depth; continue; }
        if (c == '[') { ++bracket_depth; continue; }
        if (c == ']') { if (bracket_depth > 0) --bracket_depth; continue; }
        if (paren_depth > 0 || bracket_depth > 0) continue;
        if (c == '_') out.push_back(' ');
        else out.push_back(c);
    }

    // Collapse multiple spaces
    std::string clean;
    bool prev_space = true;
    for (char c : out) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!prev_space) clean.push_back(' ');
            prev_space = true;
        } else {
            clean.push_back(c);
            prev_space = false;
        }
    }
    return trim_ws(clean);
}

std::string normalize_match_key(const std::string& text) {
    std::string cleaned = clean_game_title_for_scrape(text);
    std::string out;
    out.reserve(cleaned.size());
    for (unsigned char c : cleaned) {
        if (std::isalnum(c)) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return out;
}

int igdb_platform_id(PlatformKind platform) {
    switch (platform) {
        case PlatformKind::PsVita:    return 46;
        case PlatformKind::Homebrew:  return 46;
        case PlatformKind::Psp:       return 38;
        case PlatformKind::Ps1:       return 7;
        case PlatformKind::Nds:       return 20;
        case PlatformKind::N3ds:      return 37;
        case PlatformKind::Gba:       return 24;
        case PlatformKind::GbGbc:     return 22;
        case PlatformKind::Snes:      return 19;
        case PlatformKind::Nes:       return 18;
        case PlatformKind::N64:       return 4;
        case PlatformKind::Genesis:   return 29;
        case PlatformKind::Dreamcast: return 23;
        case PlatformKind::Pico8:     return 239;
        case PlatformKind::Other:     return 46;
    }
    return 46;
}

const char* launchbox_platform_name(PlatformKind platform) {
    switch (platform) {
        case PlatformKind::PsVita:    return "Sony Playstation Vita";
        case PlatformKind::Homebrew:  return "Sony Playstation Vita";
        case PlatformKind::Psp:       return "Sony PSP";
        case PlatformKind::Ps1:       return "Sony Playstation";
        case PlatformKind::Nds:       return "Nintendo DS";
        case PlatformKind::N3ds:      return "Nintendo 3DS";
        case PlatformKind::Gba:       return "Nintendo Game Boy Advance";
        case PlatformKind::GbGbc:     return "Nintendo Game Boy Color";
        case PlatformKind::Snes:      return "Super Nintendo Entertainment System";
        case PlatformKind::Nes:       return "Nintendo Entertainment System";
        case PlatformKind::N64:       return "Nintendo 64";
        case PlatformKind::Genesis:   return "Sega Genesis";
        case PlatformKind::Dreamcast: return "Sega Dreamcast";
        case PlatformKind::Pico8:     return "PICO-8";
        case PlatformKind::Other:     return "Sony Playstation Vita";
    }
    return "Sony Playstation Vita";
}

IgdbResult parse_igdb_json(const std::string& json) {
    IgdbResult res;
    if (json.empty() || (json.find("\"error\"") != std::string::npos && json.find("\"igdbId\"") == std::string::npos)) {
        return res;
    }
    int64_t id = 0;
    if (!find_json_field_int(json, "igdbId", id)) {
        find_json_field_int(json, "id", id);
    }
    res.igdb_id = id;
    find_json_field_str(json, "name", res.name);
    if (res.name.empty() && res.igdb_id <= 0) return res;

    res.found = true;
    find_json_field_str(json, "summary", res.summary);
    if (res.summary.size() > 360) res.summary = res.summary.substr(0, 357) + "...";
    find_json_field_str(json, "developer", res.developer);
    find_json_field_str(json, "publisher", res.publisher);

    int64_t release_ts = 0;
    if (find_json_field_int(json, "firstReleaseDate", release_ts) && release_ts > 0) {
        std::time_t tt = static_cast<std::time_t>(release_ts);
        std::tm* gmt = std::gmtime(&tt);
        if (gmt) res.release_year = std::to_string(1900 + gmt->tm_year);
    } else {
        std::string rstr;
        if (find_json_field_str(json, "firstReleaseDate", rstr) && rstr.size() >= 4) {
            res.release_year = rstr.substr(0, 4);
        }
    }

    std::string cover_id = find_nested_image_id(json, "cover");
    if (!cover_id.empty()) {
        res.cover_url = std::string(kIgdbImageBase) + "t_cover_big/" + cover_id + ".jpg";
    }
    std::string art_id = find_nested_image_id(json, "artworks");
    std::string ss_id = find_nested_image_id(json, "screenshots");
    if (!art_id.empty()) {
        res.banner_url = std::string(kIgdbImageBase) + "t_720p/" + art_id + ".jpg";
    } else if (!ss_id.empty()) {
        res.banner_url = std::string(kIgdbImageBase) + "t_720p/" + ss_id + ".jpg";
    } else if (!cover_id.empty()) {
        res.banner_url = std::string(kIgdbImageBase) + "t_720p/" + cover_id + ".jpg";
    }
    if (!ss_id.empty()) {
        res.screenshot_url = std::string(kIgdbImageBase) + "t_screenshot_med/" + ss_id + ".jpg";
    }
    return res;
}

IgdbResult query_igdb_game(const std::string& title, PlatformKind platform) {
    std::string clean = clean_game_title_for_scrape(title);
    if (clean.empty()) return {};

    // Match Cocoon's exact proxy payload: {"action":"lookup","query":"...","platformId":46}
    int pid = igdb_platform_id(platform);
    std::string body = "{\"action\":\"lookup\",\"query\":\"" + json_escape(clean) +
                       "\",\"platformId\":" + std::to_string(pid) + "}";
    HttpResponse resp = http_post_json(kIgdbProxyUrl, body, {}, 12000);
    if (resp.ok()) {
        IgdbResult r = parse_igdb_json(resp.body);
        if (r.found) return r;
    }

    // Retry without platformId for homebrew/ports/multi-platform titles
    std::string body_any = "{\"action\":\"lookup\",\"query\":\"" + json_escape(clean) + "\"}";
    HttpResponse resp2 = http_post_json(kIgdbProxyUrl, body_any, {}, 12000);
    if (resp2.ok()) {
        return parse_igdb_json(resp2.body);
    }
    return {};
}

bool load_launchbox_index(const std::string& data_root, LaunchBoxIndex& out) {
    out.entries.clear();
    out.lookup.clear();
    out.loaded = false;

    std::string path = data_root + "/launchbox_index.tsv";
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;

    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> cols;
        size_t start = 0;
        for (;;) {
            size_t tab = line.find('\t', start);
            if (tab == std::string::npos) {
                cols.push_back(line.substr(start));
                break;
            }
            cols.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (cols.size() < 12) continue;
        LaunchBoxEntry e;
        e.db_id           = cols[0];
        e.platform        = cols[1];
        e.norm_name       = cols[2];
        e.display_name    = cols[3];
        e.release_year    = cols[4];
        e.developer       = cols[5];
        e.publisher       = cols[6];
        e.box_front_file  = cols[7];
        e.fanart_bg_file  = cols[8];
        e.banner_file     = cols[9];
        e.clear_logo_file = cols[10];
        e.screenshot_file = cols[11];
        if (cols.size() >= 13) e.overview = cols[12];
        if (cols.size() > 13) e.genre = cols[13];
        size_t idx = out.entries.size();
        std::string key = to_lower_ascii(e.platform) + "|" + e.norm_name;
        out.lookup[key] = idx;
        out.entries.push_back(std::move(e));
    }
    out.loaded = !out.entries.empty();
    return out.loaded;
}

bool sync_launchbox_database(const std::string& data_root,
                             std::atomic<float>* progress_out,
                             const std::atomic<bool>* cancel_flag,
                             std::string* status_out) {
    ensure_dir_path(data_root + "/cache");
    std::string zip_path = data_root + "/cache/Metadata.zip";
    std::string tsv_path = data_root + "/launchbox_index.tsv";

    if (status_out) *status_out = "Downloading LaunchBox Metadata.zip...";
    std::atomic<float> dl_prog{0.0f};
    if (!http_download_file(kLaunchBoxZipUrl, zip_path, &dl_prog, cancel_flag, 180000)) {
        if (status_out) *status_out = "Failed to download LaunchBox Metadata.zip";
        return false;
    }
    if (progress_out) progress_out->store(0.50f);
    if (status_out) *status_out = "Indexing Vita/Retro platforms from Metadata.xml...";

    bool ok = stream_parse_launchbox_zip(zip_path, tsv_path, progress_out, cancel_flag, status_out);
    // Clean up bulky Metadata.zip once compact index is saved
    std::remove(zip_path.c_str());
    return ok;
}

const LaunchBoxEntry* find_launchbox_match(const LaunchBoxIndex& idx,
                                           const std::string& title,
                                           PlatformKind platform) {
    if (!idx.loaded || idx.entries.empty()) return nullptr;
    std::string norm = normalize_match_key(title);
    if (norm.empty()) return nullptr;
    std::string plat_low = to_lower_ascii(launchbox_platform_name(platform));

    // 1. Exact platform + normalized name match
    auto it = idx.lookup.find(plat_low + "|" + norm);
    if (it != idx.lookup.end()) return &idx.entries[it->second];

    // 2. Prefix/contains match within same platform (for subtitles like "Persona 4 Golden" vs "Persona 4: The Golden")
    const LaunchBoxEntry* best = nullptr;
    size_t best_diff = 9999;
    for (const auto& e : idx.entries) {
        if (to_lower_ascii(e.platform) != plat_low) continue;
        if (e.norm_name.find(norm) != std::string::npos || norm.find(e.norm_name) != std::string::npos) {
            size_t diff = (e.norm_name.size() > norm.size()) ? (e.norm_name.size() - norm.size())
                                                             : (norm.size() - e.norm_name.size());
            if (diff < best_diff && diff <= 14) {
                best_diff = diff;
                best = &e;
            }
        }
    }
    return best;
}

std::unordered_map<std::string, ScrapedMetadata> load_scraped_meta(const std::string& data_root) {
    std::unordered_map<std::string, ScrapedMetadata> out;
    std::ifstream ifs(data_root + "/scraped_meta.tsv", std::ios::binary);
    if (!ifs) return out;
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> cols;
        size_t start = 0;
        for (;;) {
            size_t tab = line.find('\t', start);
            if (tab == std::string::npos) {
                cols.push_back(line.substr(start));
                break;
            }
            cols.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        if (cols.size() < 11) continue;
        ScrapedMetadata m;
        m.game_id         = cols[0];
        m.title           = cols[1];
        m.release_year    = cols[2];
        m.developer       = cols[3];
        m.publisher       = cols[4];
        m.cover_path      = cols[5];
        m.hero_path       = cols[6];
        m.logo_path       = cols[7];
        m.screenshot_path = cols[8];
        m.source          = cols[9];
        m.summary         = cols[10];
        if (cols.size() > 11) m.genre = cols[11];
        if(cols.size()>15){m.box=cols[12];m.frames=cols[13];m.gallery=cols[14];m.sound=cols[15];}
        out[m.game_id] = std::move(m);
    }
    return out;
}

bool save_scraped_meta(const std::string& data_root,
                       const std::unordered_map<std::string, ScrapedMetadata>& meta) {
    ensure_dir_path(data_root);
    std::string dst = data_root + "/scraped_meta.tsv";
    std::string tmp = dst + ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs << "#COCOON_SCRAPED_META_V1\n";
    for (const auto& kv : meta) {
        const auto& m = kv.second;
        ofs << sanitize_tsv_field(m.game_id) << '\t'
            << sanitize_tsv_field(m.title) << '\t'
            << sanitize_tsv_field(m.release_year) << '\t'
            << sanitize_tsv_field(m.developer) << '\t'
            << sanitize_tsv_field(m.publisher) << '\t'
            << sanitize_tsv_field(m.cover_path) << '\t'
            << sanitize_tsv_field(m.hero_path) << '\t'
            << sanitize_tsv_field(m.logo_path) << '\t'
            << sanitize_tsv_field(m.screenshot_path) << '\t'
            << sanitize_tsv_field(m.source) << '\t'
            << sanitize_tsv_field(m.summary) << '\t' << sanitize_tsv_field(m.genre)
            << '\t' << m.box << '\t' << m.frames << '\t' << m.gallery << '\t' << m.sound << '\n';
    }
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

// ============================================================================
// ScrapeWorker (Background 60fps-safe scraper thread)
// ============================================================================
ScrapeWorker::~ScrapeWorker() {
    stop_and_join();
}

void ScrapeWorker::request_cancel() {
    cancel_.store(true);
}

void ScrapeWorker::stop_and_join() {
    cancel_.store(true);
#ifdef __vita__
    if (thread_id_ >= 0) {
        int stat = 0;
        sceKernelWaitThreadEnd(thread_id_, &stat, nullptr);
        sceKernelDeleteThread(thread_id_);
        thread_id_ = -1;
    }
#else
    if (worker_.joinable()) {
        worker_.join();
    }
#endif
    running_.store(false);
}

ScrapeProgressSnapshot ScrapeWorker::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    auto s = state_;
    s.sub_progress = sub_progress_.load();
    return s;
}

std::vector<ScrapedMetadata> ScrapeWorker::drain_completed() {
    std::lock_guard<std::mutex> lk(mu_);
    std::vector<ScrapedMetadata> out;
    out.swap(newly_completed_);
    return out;
}

#ifdef __vita__
int ScrapeWorker::vita_thread_entry(SceSize /*args*/, void* argp) {
    auto* self = *reinterpret_cast<ScrapeWorker**>(argp);
    self->worker_main();
    return 0;
}
#endif

void ScrapeWorker::start_batch(const std::string& data_root,
                               std::vector<ScrapeJobItem> jobs,
                               ScrapeSourceMode source_mode,
                               bool overwrite_existing,
                               bool sync_launchbox_first) {
    stop_and_join();
    data_root_ = data_root;
    jobs_ = std::move(jobs);
    source_mode_ = source_mode;
    overwrite_existing_ = overwrite_existing;
    sync_launchbox_first_ = sync_launchbox_first;
    sync_only_ = false;
    cancel_.store(false);
    sub_progress_.store(0.0f);

    {
        std::lock_guard<std::mutex> lk(mu_);
        state_ = {};
        state_.active = true;
        state_.total_count = static_cast<int>(jobs_.size());
        state_.status_text = "Starting artwork & banner scrape...";
        newly_completed_.clear();
    }

    running_.store(true);
#ifdef __vita__
    thread_id_ = sceKernelCreateThread("cocoon_scrape", vita_thread_entry, 0x10000100, 192 * 1024, 0, 0, nullptr);
    if (thread_id_ >= 0) {
        ScrapeWorker* self = this;
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        running_.store(false);
    }
#else
    worker_ = std::thread(&ScrapeWorker::worker_main, this);
#endif
}

void ScrapeWorker::start_launchbox_sync_only(const std::string& data_root) {
    stop_and_join();
    data_root_ = data_root;
    jobs_.clear();
    sync_launchbox_first_ = true;
    sync_only_ = true;
    cancel_.store(false);
    sub_progress_.store(0.0f);

    {
        std::lock_guard<std::mutex> lk(mu_);
        state_ = {};
        state_.active = true;
        state_.syncing_launchbox = true;
        state_.status_text = "Connecting to LaunchBox Games Database...";
        newly_completed_.clear();
    }

    running_.store(true);
#ifdef __vita__
    thread_id_ = sceKernelCreateThread("cocoon_lb_sync", vita_thread_entry, 0x10000100, 192 * 1024, 0, 0, nullptr);
    if (thread_id_ >= 0) {
        ScrapeWorker* self = this;
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        running_.store(false);
    }
#else
    worker_ = std::thread(&ScrapeWorker::worker_main, this);
#endif
}

void ScrapeWorker::worker_main() {
    ensure_dir_path(data_root_ + "/art/icons");
    ensure_dir_path(data_root_ + "/art/banners");
    ensure_dir_path(data_root_ + "/art/logos");
    ensure_dir_path(data_root_ + "/art/screenshots");

    LaunchBoxIndex lb_idx;
    if (source_mode_ != ScrapeSourceMode::IgdbOnly || sync_only_) {
        bool have_lb = load_launchbox_index(data_root_, lb_idx);
        if ((!have_lb && sync_launchbox_first_) || sync_only_) {
            {
                std::lock_guard<std::mutex> lk(mu_);
                state_.syncing_launchbox = true;
                state_.status_text = "Downloading LaunchBox Games Database...";
            }
            std::string lb_msg;
            bool ok = sync_launchbox_database(data_root_, &sub_progress_, &cancel_, &lb_msg);
            if (ok) {
                load_launchbox_index(data_root_, lb_idx);
            }
            {
                std::lock_guard<std::mutex> lk(mu_);
                state_.syncing_launchbox = false;
                state_.status_text = lb_msg.empty() ? (ok ? "LaunchBox DB synced" : "LaunchBox sync skipped") : lb_msg;
            }
            if (sync_only_) {
                std::lock_guard<std::mutex> lk(mu_);
                state_.active = false;
                state_.finished = true;
                state_.cancelled = cancel_.load();
                running_.store(false);
                return;
            }
        }
    }

    auto persisted = load_scraped_meta(data_root_);
    std::string key;
#ifdef __vita__
    std::ifstream keys(data_root_+"/iidb.key");
    if(source_mode_==ScrapeSourceMode::IgdbAndLaunchBox) keys>>key;
#endif

    for (size_t i = 0; i < jobs_.size(); ++i) {
        if (cancel_.load()) break;
        const auto& job = jobs_[i];
        {
            std::lock_guard<std::mutex> lk(mu_);
            state_.done_count = static_cast<int>(i);
            state_.status_text = "Scraping: " + job.title;
        }

        std::string safe_id = safe_filename_id(job.game_id);

        std::string banner_dst = data_root_ + "/art/banners/" + safe_id + ".jpg";
        std::string logo_dst = data_root_ + "/art/logos/" + safe_id + ".png";
        std::string ss_dst = data_root_ + "/art/screenshots/" + safe_id + ".jpg";

        ScrapedMetadata meta;
        meta.game_id = job.game_id;
        meta.title = job.title;

        std::string cover_url;
        std::string banner_url;
        std::string logo_url;
        std::string ss_url;
        bool used_lb = false;
        bool used_igdb = false;

        ScrapedMetadata primary;
        if(!key.empty()) primary=iidb_lookup(key,job.title,job.platform,data_root_+"/art/icons/"+safe_id+"-ii",cancel_,overwrite_existing_);
        // 1. Check LaunchBox local index first (fast, includes Clear Logo + Fanart Background + Box Front!)
        if (source_mode_ != ScrapeSourceMode::IgdbOnly && lb_idx.loaded) {
            if (const auto* lb = find_launchbox_match(lb_idx, job.title, job.platform)) {
                used_lb = true;
                if (!lb->overview.empty()) meta.summary = lb->overview;
                meta.genre = lb->genre;
                if (!lb->developer.empty()) meta.developer = lb->developer;
                if (!lb->publisher.empty()) meta.publisher = lb->publisher;
                if (!lb->release_year.empty()) meta.release_year = lb->release_year;
                if (!lb->box_front_file.empty()) {
                    cover_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->box_front_file);
                }
                if (!lb->fanart_bg_file.empty()) {
                    banner_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->fanart_bg_file);
                } else if (!lb->banner_file.empty()) {
                    banner_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->banner_file);
                } else if (!lb->screenshot_file.empty()) {
                    banner_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->screenshot_file);
                }
                if (!lb->clear_logo_file.empty()) {
                    logo_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->clear_logo_file);
                }
                if (!lb->screenshot_file.empty()) {
                    ss_url = std::string(kLaunchBoxImgBase) + url_encode_path(lb->screenshot_file);
                }
            }
        }

        // 2. Query Cocoon IGDB Proxy for missing cover/banner/summary/metadata (instant cloud lookup!)
        if (source_mode_ != ScrapeSourceMode::LaunchBoxOnly &&
            (cover_url.empty() || banner_url.empty() || meta.summary.empty())) {
            IgdbResult igdb = query_igdb_game(job.title, job.platform);
            if (igdb.found) {
                used_igdb = true;
                if (meta.summary.empty()) meta.summary = igdb.summary;
                if (meta.developer.empty()) meta.developer = igdb.developer;
                if (meta.publisher.empty()) meta.publisher = igdb.publisher;
                if (meta.release_year.empty()) meta.release_year = igdb.release_year;
                if (cover_url.empty()) cover_url = igdb.cover_url;
                if (banner_url.empty()) banner_url = igdb.banner_url;
                if (ss_url.empty()) ss_url = igdb.screenshot_url;
            }
        }

        if(!primary.hero_path.empty())banner_url.clear();
        if(!primary.logo_path.empty())logo_url.clear();
        if(!primary.screenshot_path.empty())ss_url.clear();
        bool got_any = false;
        // A box front is not a square launcher icon. Keep installed icons intact.
        const auto icon_dst=data_root_+"/art/icons/"+safe_id+".jpg";
        bool steam=false;
        if(source_mode_==ScrapeSourceMode::IgdbAndLaunchBox && !cancel_.load() &&
           (primary.cover_path.empty() || primary.hero_path.empty() || primary.logo_path.empty()) &&
           (overwrite_existing_ || !file_nonempty(logo_dst) || !file_nonempty(banner_dst) || !file_nonempty(icon_dst))){
            auto result=http_get("https://store.steampowered.com/api/storesearch/?l=english&cc=US&term="+url_encode_path(job.title),{},6500,128*1024);
            std::string name;int64_t id=0;
            auto at=result.body.find("\"items\"");
            if(result.ok() && at!=std::string::npos && find_json_field_int(result.body,"id",id,at) &&
               id>0 && id<100000000 && find_json_field_str(result.body,"name",name,at) &&
               !normalize_match_key(name).empty() && normalize_match_key(name)==normalize_match_key(job.title)){
                auto app=std::to_string(id);
                auto base="https://shared.fastly.steamstatic.com/store_item_assets/steam/apps/"+app+"/";
                auto fetch=[&](const std::string& url,const std::string& dst){
                    if(cancel_.load() || (!overwrite_existing_ && file_nonempty(dst)))return false;
                    if(!http_download_file(url,dst,nullptr,&cancel_,12000))return false;
                    got_any=steam=true;return true;
                };
                if(primary.logo_path.empty() && fetch(base+"logo.png",logo_dst))logo_url.clear();
                if(primary.hero_path.empty() && fetch(base+"library_hero.jpg",banner_dst))banner_url.clear();
                if(primary.cover_path.empty() && !cancel_.load() && (overwrite_existing_ || !file_nonempty(icon_dst))){
                    auto info=http_get("https://api.steamcmd.net/v1/info/"+app,{},6000,512*1024);
                    std::string hash;
                    if(info.ok() && find_json_field_str(info.body,"icon",hash) && hash.size()==40 &&
                       hash.find_first_not_of("0123456789abcdefABCDEF")==std::string::npos)
                        fetch("https://cdn.cloudflare.steamstatic.com/steamcommunity/public/images/apps/"+app+"/"+hash+".jpg",icon_dst);
                }
            }
        }
        if(file_nonempty(icon_dst))meta.cover_path=icon_dst;

        if (!banner_url.empty() && (overwrite_existing_ || !file_nonempty(banner_dst))) {
            if (http_download_file(banner_url, banner_dst, nullptr, &cancel_, 25000)) {
                meta.hero_path = banner_dst;
                got_any = true;
            }
        } else if (file_nonempty(banner_dst)) {
            meta.hero_path = banner_dst;
        }

        if (!logo_url.empty() && (overwrite_existing_ || !file_nonempty(logo_dst))) {
            if (http_download_file(logo_url, logo_dst, nullptr, &cancel_, 20000)) {
                meta.logo_path = logo_dst;
                got_any = true;
            }
        } else if (file_nonempty(logo_dst)) {
            meta.logo_path = logo_dst;
        }

        if (!ss_url.empty() && (overwrite_existing_ || !file_nonempty(ss_dst))) {
            if (http_download_file(ss_url, ss_dst, nullptr, &cancel_, 20000)) {
                meta.screenshot_path = ss_dst;
            }
        } else if (file_nonempty(ss_dst)) {
            meta.screenshot_path = ss_dst;
        }

        if (used_igdb && used_lb) meta.source = "IGDB + LaunchBox";
        else if (used_lb) meta.source = "LaunchBox DB";
        else if (used_igdb) meta.source = "IGDB";

        if(steam)meta.source=meta.source.empty()?"Steam":"Steam + "+meta.source;
        if(!primary.title.empty()){
            primary.source="iiDB"+(meta.source.empty()?std::string{}:" + "+meta.source);
            if(primary.developer.empty()) primary.developer=meta.developer;
            if(primary.publisher.empty()) primary.publisher=meta.publisher;
            if(primary.release_year.empty()) primary.release_year=meta.release_year;
            if(primary.cover_path.empty()) primary.cover_path=meta.cover_path;
            if(primary.hero_path.empty()) primary.hero_path=meta.hero_path;
            if(primary.logo_path.empty()) primary.logo_path=meta.logo_path;
            if(primary.screenshot_path.empty()) primary.screenshot_path=meta.screenshot_path;
            primary.summary=meta.summary; primary.genre=meta.genre; primary.game_id=job.game_id;
            meta=primary; got_any=true;
        }
        if(cancel_.load())break;
        if (got_any || !meta.summary.empty()) {
            auto old=persisted.find(job.game_id);
            if(old!=persisted.end() && old->second.source.find("iiDB")==0 && source_mode_==ScrapeSourceMode::IgdbAndLaunchBox){
                const auto& prev=old->second;
                if(primary.title.empty()){
                    auto fresh=meta;
                    meta=prev;
                    if(meta.summary.empty())meta.summary=fresh.summary;
                    if(meta.genre.empty())meta.genre=fresh.genre;
                    if(meta.cover_path.empty())meta.cover_path=fresh.cover_path;
                    if(meta.hero_path.empty())meta.hero_path=fresh.hero_path;
                    if(meta.logo_path.empty())meta.logo_path=fresh.logo_path;
                    if(meta.screenshot_path.empty())meta.screenshot_path=fresh.screenshot_path;
                }
                if(meta.frames.empty())meta.frames=prev.frames;
                if(meta.gallery.empty())meta.gallery=prev.gallery;
                if(meta.box.empty())meta.box=prev.box;
                if(meta.sound.empty())meta.sound=prev.sound;
            }
            persisted[meta.game_id] = meta;
            save_scraped_meta(data_root_, persisted);
            std::lock_guard<std::mutex> lk(mu_);
            state_.succeeded_count++;
            state_.last_scraped = meta;
            newly_completed_.push_back(meta);
        }

        {
            std::lock_guard<std::mutex> lk(mu_);
            state_.done_count = static_cast<int>(i + 1);
        }
    }

    std::lock_guard<std::mutex> lk(mu_);
    state_.active = false;
    state_.finished = true;
    state_.cancelled = cancel_.load();
    state_.status_text = state_.cancelled
        ? "Scrape cancelled"
        : ("Scraped " + std::to_string(state_.succeeded_count) + " of " + std::to_string(state_.total_count) + " games");
    running_.store(false);
}

}  // namespace cocoon
