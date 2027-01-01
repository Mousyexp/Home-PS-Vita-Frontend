#include "data/user_meta.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace cocoon {

namespace fs = std::filesystem;

namespace {

std::string trim_str(const std::string& s) {
    size_t a = 0;
    while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
    size_t b = s.size();
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
    return s.substr(a, b - a);
}

std::string sanitize_id(std::string s) {
    for (char& c : s) {
        if (c == '\r' || c == '\n' || c == '=' || c == '|' || c == ',') c = '_';
    }
    return s;
}

}  // namespace

UserLibraryMeta load_user_meta(const std::string& data_root) {
    UserLibraryMeta out;
    std::ifstream ifs(data_root + "/user_meta.ini");
    if (!ifs) return out;

    std::string line;
    while (std::getline(ifs, line)) {
        line = trim_str(line);
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim_str(line.substr(0, eq));
        std::string val = trim_str(line.substr(eq + 1));
        if (val.empty()) continue;

        if (key == "fav") {
            out.favorited_ids.insert(val);
            out.unfavorited_ids.erase(val);
        } else if (key == "unfav") {
            out.unfavorited_ids.insert(val);
            out.favorited_ids.erase(val);
        } else if (key == "playtime") {
            auto bar = val.find('|');
            if (bar != std::string::npos) {
                std::string id = val.substr(0, bar);
                try {
                    int secs = std::stoi(val.substr(bar + 1));
                    if (!id.empty() && secs >= 0) out.playtime_seconds[id] = secs;
                } catch (...) {}
            }
        } else if (key == "last_played") {
            auto bar = val.find('|');
            if (bar != std::string::npos) {
                std::string id = val.substr(0, bar);
                try {
                    int64_t ep = std::stoll(val.substr(bar + 1));
                    if (!id.empty() && ep > 0) out.last_played_epoch[id] = ep;
                } catch (...) {}
            }
        } else if (key == "folder_item") {
            auto bar = val.find('|');
            if (bar != std::string::npos) out.folder_order[val.substr(0,bar)].push_back(val.substr(bar+1));
        } else if (key == "home_order") {
            out.home_order.clear();
            std::stringstream ss(val);
            std::string item;
            while (std::getline(ss, item, ',')) {
                item = trim_str(item);
                if (!item.empty()) out.home_order.push_back(item);
            }
        }
    }
    return out;
}

bool save_user_meta(const std::string& data_root, const UserLibraryMeta& meta) {
    std::error_code ec;
    fs::create_directories(data_root, ec);

    const std::string final_path = data_root + "/user_meta.ini";
    const std::string tmp_path = final_path + ".tmp";

    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) return false;
        ofs << "# Cocoon Vita User Library Metadata (favorites, playtime, recents, Edit Grid order)\n";

        std::vector<std::string> favs(meta.favorited_ids.begin(), meta.favorited_ids.end());
        std::sort(favs.begin(), favs.end());
        for (const auto& id : favs) {
            ofs << "fav=" << sanitize_id(id) << "\n";
        }

        std::vector<std::string> unfavs(meta.unfavorited_ids.begin(), meta.unfavorited_ids.end());
        std::sort(unfavs.begin(), unfavs.end());
        for (const auto& id : unfavs) {
            ofs << "unfav=" << sanitize_id(id) << "\n";
        }

        std::vector<std::pair<std::string, int>> pts(meta.playtime_seconds.begin(), meta.playtime_seconds.end());
        std::sort(pts.begin(), pts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [id, secs] : pts) {
            if (secs > 0) ofs << "playtime=" << sanitize_id(id) << "|" << secs << "\n";
        }

        std::vector<std::pair<std::string, int64_t>> lps(meta.last_played_epoch.begin(), meta.last_played_epoch.end());
        std::sort(lps.begin(), lps.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [id, ep] : lps) {
            if (ep > 0) ofs << "last_played=" << sanitize_id(id) << "|" << ep << "\n";
        }

        for (const auto& [folder, ids] : meta.folder_order)
            for (const auto& id : ids)
                ofs << "folder_item=" << sanitize_id(folder) << "|" << sanitize_id(id) << '\n';
        if (!meta.home_order.empty()) {
            ofs << "home_order=";
            for (size_t i = 0; i < meta.home_order.size(); ++i) {
                if (i > 0) ofs << ",";
                ofs << sanitize_id(meta.home_order[i]);
            }
            ofs << "\n";
        }
        ofs.flush();
        if (!ofs.good()) return false;
    }

    fs::rename(tmp_path, final_path, ec);
    if (ec) {
        fs::remove(final_path, ec);
        ec.clear();
        fs::rename(tmp_path, final_path, ec);
    }
    return !ec;
}

void apply_user_meta_to_library(LibraryData& lib, const UserLibraryMeta& meta) {
    // 1. Apply favorite toggles & accumulated playtime onto games
    for (auto& g : lib.games) {
        if (meta.favorited_ids.count(g.id)) g.favorite = true;
        else if (meta.unfavorited_ids.count(g.id)) g.favorite = false;

        auto pt_it = meta.playtime_seconds.find(g.id);
        if (pt_it != meta.playtime_seconds.end()) {
            g.playtime_seconds = std::max(g.playtime_seconds, pt_it->second);
        }
    }

    // 2. Sync favorites smart folder count & home_items game copies
    size_t fav_count = 0;
    for (const auto& g : lib.games) {
        if (g.favorite) ++fav_count;
    }
    for (auto& hi : lib.home_items) {
        if (hi.is_folder && hi.folder_id == "smart_favorites") {
            hi.subtitle = std::to_string(fav_count) + (fav_count == 1 ? " title" : " titles");
        } else if (!hi.is_folder) {
            if (const auto* g = lib.find_game(hi.id)) {
                hi.favorite = g->favorite;
                hi.playtime_seconds = g->playtime_seconds;
            }
        }
    }

    // 3. Reorder home_items according to saved Edit Grid home_order (preserving newly discovered items at the end)
    if (!meta.home_order.empty() && !lib.home_items.empty()) {
        std::unordered_map<std::string, size_t> rank;
        for (size_t i = 0; i < meta.home_order.size(); ++i) {
            rank.emplace(meta.home_order[i], i);
        }
        std::stable_sort(lib.home_items.begin(), lib.home_items.end(),
                         [&](const GameItem& a, const GameItem& b) {
                             auto ia = rank.find(a.id);
                             auto ib = rank.find(b.id);
                             bool ha = (ia != rank.end());
                             bool hb = (ib != rank.end());
                             if (ha && hb) return ia->second < ib->second;
                             if (ha != hb) return ha;
                             return false;
                         });
    }
}

}  // namespace cocoon
