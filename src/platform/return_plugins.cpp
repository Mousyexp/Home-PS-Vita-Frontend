#include "platform/return_plugins.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace cocoon {

namespace {

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

ReturnPluginStatus detect_return_plugin_from_tai_config(const std::string& tai_config_text) {
    bool has_val = false;
    bool has_rtl = false;

    std::istringstream iss(tai_config_text);
    std::string line;
    while (std::getline(iss, line)) {
        // Trim leading whitespace
        size_t start = line.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) continue;
        if (line[start] == '#' || line[start] == '*') continue;
        std::string lower = to_lower(line.substr(start));

        if (lower.find("vitaautolauncher.suprx") != std::string::npos ||
            lower.find("valcover.skprx") != std::string::npos) {
            has_val = true;
        }
        if (lower.find("return-to-launcher.suprx") != std::string::npos ||
            lower.find("return-to-launcher-hide-livearea.skprx") != std::string::npos) {
            has_rtl = true;
        }
    }

    if (has_val && has_rtl) return ReturnPluginStatus::ConflictBothInstalled;
    if (has_val) return ReturnPluginStatus::VitaAutoLauncher;
    if (has_rtl) return ReturnPluginStatus::ReturnToLauncher;
    return ReturnPluginStatus::None;
}

const char* return_plugin_status_label(ReturnPluginStatus status) {
    switch (status) {
        case ReturnPluginStatus::None:
            return "None (LiveArea default)";
        case ReturnPluginStatus::VitaAutoLauncher:
            return "Vita Auto Launcher (Active)";
        case ReturnPluginStatus::ReturnToLauncher:
            return "Return to Launcher (Active)";
        case ReturnPluginStatus::ConflictBothInstalled:
            return "CONFLICT: Both VAL & RTL installed! Disable one.";
    }
    return "Unknown";
}

std::vector<std::pair<std::string, int>> parse_val_played_log(const std::string& content) {
    std::vector<std::pair<std::string, int>> entries;
    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        std::istringstream ls(line);
        std::string tid;
        int secs = 0;
        if (ls >> tid >> secs && tid.size() == 9 && secs > 0) {
            entries.emplace_back(tid, secs);
        }
    }
    return entries;
}

std::string build_rtl_theme_ini(const std::string& display_name,
                                int theme_version,
                                Color bg_color,
                                Color accent_color,
                                Color text_color) {
    auto hex_rgb = [](Color c) -> std::string {
        auto u8 = [](float f) -> unsigned {
            if (f <= 0.0f) return 0u;
            if (f >= 1.0f) return 255u;
            return static_cast<unsigned>(f * 255.0f + 0.5f);
        };
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", u8(c.r), u8(c.g), u8(c.b));
        return buf;
    };

    std::ostringstream oss;
    oss << "# Auto-generated PS menu theme for Return to Launcher v1.3+\n";
    oss << "name=" << display_name << "\n";
    oss << "version=" << theme_version << "\n";
    oss << "layout=glass_card\n";
    oss << "bg_color=" << hex_rgb(bg_color) << "\n";
    oss << "accent_color=" << hex_rgb(accent_color) << "\n";
    oss << "text_color=" << hex_rgb(text_color) << "\n";
    return oss.str();
}

}  // namespace cocoon
