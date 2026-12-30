#include "platform/return_plugins.hpp"

#include <algorithm>
#include <cctype>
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

}  // namespace cocoon
