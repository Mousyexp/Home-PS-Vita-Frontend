#include "data/custom_folders.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cocoon {

namespace {

std::string to_lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

uint32_t color_to_rgb24(Color c) {
    auto u8 = [](float f) -> uint32_t {
        if (f <= 0.0f) return 0;
        if (f >= 1.0f) return 255;
        return static_cast<uint32_t>(f * 255.0f + 0.5f);
    };
    return (u8(c.r) << 16) | (u8(c.g) << 8) | u8(c.b);
}

}  // namespace

const char* sort_mode_name(LibrarySortMode mode) {
    switch (mode) {
        case LibrarySortMode::Manual:     return "Manual";
        case LibrarySortMode::TitleAZ:    return "A-Z";
        case LibrarySortMode::MostPlayed: return "Most Played";
        case LibrarySortMode::Platform:   return "Platform";
    }
    return "Manual";
}

std::vector<FolderItem> load_custom_folders(const std::string& data_root) {
    std::vector<FolderItem> out;
    std::ifstream ifs(data_root + "/folders.ini");
    if (!ifs) return out;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        // Format: id|name|rgb_hex|id1,id2,id3
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string part;
        while (std::getline(ss, part, '|')) cols.push_back(part);
        if (cols.size() < 3 || cols[0].empty() || cols[1].empty()) continue;

        FolderItem f;
        f.id = cols[0];
        f.name = cols[1];
        f.smart = false;
        f.icon_name = "folder";
        try {
            unsigned long rgb = std::stoul(cols[2], nullptr, 16);
            f.badge_color = Color::from_hex(static_cast<uint32_t>(rgb));
        } catch (...) {
            f.badge_color = Color::from_hex(0x5E9BFF);
        }
        if (cols.size() >= 4 && !cols[3].empty()) {
            std::stringstream is(cols[3]);
            std::string gid;
            while (std::getline(is, gid, ',')) {
                if (!gid.empty()) f.item_ids.push_back(gid);
            }
        }
        out.push_back(std::move(f));
    }
    return out;
}

bool save_custom_folders(const std::string& data_root, const std::vector<FolderItem>& folders) {
    std::error_code ec;
    std::filesystem::create_directories(data_root, ec);
    const std::string tmp = data_root + "/folders.ini.tmp";
    const std::string dst = data_root + "/folders.ini";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    for (const auto& f : folders) {
        if (f.smart) continue;
        char hex[16]{};
        std::snprintf(hex, sizeof(hex), "%06X", color_to_rgb24(f.badge_color));
        ofs << f.id << '|' << f.name << '|' << hex << '|';
        for (size_t i = 0; i < f.item_ids.size(); ++i) {
            if (i > 0) ofs << ',';
            ofs << f.item_ids[i];
        }
        ofs << '\n';
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

void sort_game_items(std::vector<GameItem>& items, LibrarySortMode mode) {
    if (mode == LibrarySortMode::Manual) return;
    std::stable_sort(items.begin(), items.end(), [&](const GameItem& a, const GameItem& b) {
        if (a.is_folder != b.is_folder) return a.is_folder > b.is_folder;
        switch (mode) {
            case LibrarySortMode::TitleAZ:
                return to_lower_ascii(a.title) < to_lower_ascii(b.title);
            case LibrarySortMode::MostPlayed:
                if (a.playtime_seconds != b.playtime_seconds) {
                    return a.playtime_seconds > b.playtime_seconds;
                }
                return to_lower_ascii(a.title) < to_lower_ascii(b.title);
            case LibrarySortMode::Platform:
                if (a.platform != b.platform) {
                    return static_cast<int>(a.platform) < static_cast<int>(b.platform);
                }
                return to_lower_ascii(a.title) < to_lower_ascii(b.title);
            default:
                return false;
        }
    });
}

std::vector<const GameItem*> filter_game_items(const std::vector<GameItem>& games,
                                               const std::string& query,
                                               int platform_filter) {
    std::vector<const GameItem*> out;
    std::string q = to_lower_ascii(query);
    for (const auto& g : games) {
        if (g.is_folder) continue;
        if (platform_filter >= 0 && static_cast<int>(g.platform) != platform_filter) continue;
        if (!q.empty()) {
            std::string hay = to_lower_ascii(g.title + " " + g.subtitle + " " + g.genre + " " + g.title_id);
            if (hay.find(q) == std::string::npos) continue;
        }
        out.push_back(&g);
    }
    return out;
}

}  // namespace cocoon
