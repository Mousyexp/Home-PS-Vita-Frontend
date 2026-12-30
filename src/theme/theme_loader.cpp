#include "theme/theme_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cocoon {

namespace fs = std::filesystem;

namespace {

std::string to_upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool extract_json_string(const std::string& src, const std::string& key, std::string& out) {
    std::string needle = "\"" + key + "\"";
    auto pos = src.find(needle);
    if (pos == std::string::npos) return false;
    pos = src.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    pos = src.find_first_not_of(" \t\r\n", pos + 1);
    if (pos == std::string::npos || src[pos] != '"') return false;
    ++pos;
    std::string val;
    while (pos < src.size()) {
        char c = src[pos++];
        if (c == '\\' && pos < src.size()) {
            val.push_back(src[pos++]);
        } else if (c == '"') {
            out = std::move(val);
            return true;
        } else {
            val.push_back(c);
        }
    }
    return false;
}

bool extract_json_bool(const std::string& src, const std::string& key, bool& out) {
    std::string needle = "\"" + key + "\"";
    auto pos = src.find(needle);
    if (pos == std::string::npos) return false;
    pos = src.find(':', pos + needle.size());
    if (pos == std::string::npos) return false;
    pos = src.find_first_not_of(" \t\r\n", pos + 1);
    if (pos == std::string::npos) return false;
    if (src.compare(pos, 4, "true") == 0) { out = true; return true; }
    if (src.compare(pos, 5, "false") == 0) { out = false; return true; }
    return false;
}

std::string extract_json_object(const std::string& src, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    auto pos = src.find(needle);
    if (pos == std::string::npos) return {};
    pos = src.find('{', pos + needle.size());
    if (pos == std::string::npos) return {};
    bool in_str = false;
    int depth = 0;
    for (size_t i = pos; i < src.size(); ++i) {
        char c = src[i];
        if (c == '\\' && in_str) { ++i; continue; }
        if (c == '"') in_str = !in_str;
        else if (!in_str) {
            if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) return src.substr(pos, i - pos + 1);
        }
    }
    return {};
}

std::optional<Color> parse_hex_color(const std::string& hex) {
    if (hex.empty()) return std::nullopt;
    std::string s = (hex[0] == '#') ? hex.substr(1) : hex;
    if (s.size() != 6 && s.size() != 8) return std::nullopt;
    char* endp = nullptr;
    unsigned long v = std::strtoul(s.c_str(), &endp, 16);
    if (!endp || *endp != '\0') return std::nullopt;
    if (s.size() == 6) {
        return Color::from_hex(static_cast<uint32_t>(v), 1.0f);
    }
    uint8_t a = static_cast<uint8_t>((v >> 24) & 0xFF);
    uint8_t r = static_cast<uint8_t>((v >> 16) & 0xFF);
    uint8_t g = static_cast<uint8_t>((v >> 8) & 0xFF);
    uint8_t b = static_cast<uint8_t>(v & 0xFF);
    return Color::from_rgba8(r, g, b, a);
}

void read_opt_color(const std::string& obj, const char* key, std::optional<Color>& dst) {
    std::string s;
    if (extract_json_string(obj, key, s)) {
        if (auto c = parse_hex_color(s)) dst = *c;
    }
}

}  // namespace

bool parse_cocoon_theme_json(const std::string& json_text,
                             const std::string& theme_dir,
                             const std::string& theme_id,
                             CustomThemeDef& out) {
    out = CustomThemeDef{};
    out.id = theme_id;
    out.root_dir = theme_dir;

    if (!extract_json_string(json_text, "name", out.name) || out.name.empty()) {
        return false;
    }
    extract_json_string(json_text, "author", out.author);
    extract_json_string(json_text, "version", out.version);

    std::string mode_str;
    if (extract_json_string(json_text, "theme_mode", mode_str)) {
        std::string u = to_upper(mode_str);
        if (u == "LIGHT") out.theme_mode = ThemeMode::Light;
        else if (u == "OLED") out.theme_mode = ThemeMode::Oled;
        else if (u == "DARK") out.theme_mode = ThemeMode::Dark;
    }

    std::string wp_main;
    if (extract_json_string(json_text, "wallpaper_main", wp_main) && !wp_main.empty() && !theme_dir.empty()) {
        std::string cand = theme_dir + "/wallpapers/" + wp_main;
        if (fs::exists(cand)) out.wallpaper_main_path = cand;
        else if (fs::exists(cand + ".png")) out.wallpaper_main_path = cand + ".png";
    }

    std::string cs = extract_json_object(json_text, "color_scheme");
    if (!cs.empty()) {
        read_opt_color(cs, "background_gradient_start", out.bg_top);
        read_opt_color(cs, "background_gradient_end", out.bg_bottom);
        read_opt_color(cs, "card_gradient_start", out.card_bg);
        read_opt_color(cs, "tile_background", out.tile_bg);
        read_opt_color(cs, "tile_border", out.tile_border);
        read_opt_color(cs, "text_primary", out.text_primary);
        read_opt_color(cs, "text_secondary", out.text_secondary);
        read_opt_color(cs, "accent_gradient_start", out.accent_start);
        read_opt_color(cs, "accent_gradient_end", out.accent_end);
    }

    std::string st = extract_json_object(json_text, "settings");
    if (!st.empty()) {
        std::string mat;
        if (extract_json_string(st, "surface_material", mat)) {
            std::string u = to_upper(mat);
            if (u == "GLASS") out.surface_material = SurfaceMaterial::Glass;
            else if (u == "SOLID") out.surface_material = SurfaceMaterial::Solid;
        }
        std::string hs;
        if (extract_json_string(st, "hero_display_style", hs)) {
            std::string u = to_upper(hs);
            if (u == "VIGNETTE") out.hero_style = HeroStyle::Vignette;
            else if (u == "FULLSCREEN") out.hero_style = HeroStyle::Fullscreen;
            else if (u == "NONE") out.hero_style = HeroStyle::None;
        }
        bool b = false;
        if (extract_json_bool(st, "dock_on_top", b)) out.dock_on_top = b;
        if (extract_json_bool(st, "corner_hints", b)) out.corner_hints = b;
    }

    return true;
}

std::vector<CustomThemeDef> scan_custom_themes(const std::string& data_root) {
    std::vector<CustomThemeDef> out;
    std::error_code ec;
    fs::path themes_dir = fs::path(data_root) / "themes";
    if (!fs::exists(themes_dir, ec) || !fs::is_directory(themes_dir, ec)) return out;

    for (const auto& entry : fs::directory_iterator(themes_dir, ec)) {
        if (!entry.is_directory(ec)) continue;
        fs::path tj = entry.path() / "theme.json";
        if (!fs::exists(tj, ec)) continue;
        std::ifstream ifs(tj);
        if (!ifs) continue;
        std::ostringstream oss;
        oss << ifs.rdbuf();
        CustomThemeDef def;
        if (parse_cocoon_theme_json(oss.str(), entry.path().string(), entry.path().filename().string(), def)) {
            out.push_back(std::move(def));
        }
    }
    std::sort(out.begin(), out.end(), [](const CustomThemeDef& a, const CustomThemeDef& b) {
        return a.name < b.name;
    });
    return out;
}

void apply_custom_theme_palette(const CustomThemeDef& theme, ThemePalette& pal) {
    if (theme.bg_top) pal.bg_top = *theme.bg_top;
    if (theme.bg_bottom) pal.bg_bottom = *theme.bg_bottom;
    if (theme.card_bg) pal.card_bg = *theme.card_bg;
    if (theme.tile_bg) pal.tile_bg = *theme.tile_bg;
    if (theme.tile_border) pal.tile_border = *theme.tile_border;
    if (theme.text_primary) pal.text_primary = *theme.text_primary;
    if (theme.text_secondary) pal.text_secondary = *theme.text_secondary;
    if (theme.accent_start) pal.accent_start = *theme.accent_start;
    if (theme.accent_end) pal.accent_end = *theme.accent_end;
}

}  // namespace cocoon
