#include "data/state_store.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace cocoon {

namespace {

std::string escape_val(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\n' || c == '\r') out.push_back(' ');
        else out.push_back(c);
    }
    return out;
}

int parse_int(const std::unordered_map<std::string, std::string>& kv, const char* key, int def) {
    auto it = kv.find(key);
    if (it == kv.end()) return def;
    try {
        return std::stoi(it->second);
    } catch (...) {
        return def;
    }
}

int64_t parse_i64(const std::unordered_map<std::string, std::string>& kv, const char* key, int64_t def) {
    auto it = kv.find(key);
    if (it == kv.end()) return def;
    try {
        return std::stoll(it->second);
    } catch (...) {
        return def;
    }
}

bool parse_bool(const std::unordered_map<std::string, std::string>& kv, const char* key, bool def) {
    return parse_int(kv, key, def ? 1 : 0) != 0;
}

std::string parse_str(const std::unordered_map<std::string, std::string>& kv, const char* key,
                      const std::string& def) {
    auto it = kv.find(key);
    return (it != kv.end()) ? it->second : def;
}

}  // namespace

bool save_settings_and_state(const std::string& dir_path,
                             const LauncherSettings& s,
                             const SavedSessionState& st) {
    std::error_code ec;
    std::filesystem::create_directories(dir_path, ec);

    const std::string tmp_path = dir_path + "/state.ini.tmp";
    const std::string final_path = dir_path + "/state.ini";

    std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;

    ofs << "theme_mode=" << static_cast<int>(s.theme_mode) << "\n";
    ofs << "accent_index=" << s.accent_index << "\n";
    ofs << "surface_material=" << static_cast<int>(s.surface_material) << "\n";
    ofs << "hero_style=" << static_cast<int>(s.hero_style) << "\n";
    ofs << "one_row_style=" << static_cast<int>(s.one_row_style) << "\n";
    ofs << "cursor_style=" << static_cast<int>(s.cursor_style) << "\n";
    ofs << "grid_rows=" << s.grid_rows << "\n";
    ofs << "page_mode=" << (s.page_mode ? 1 : 0) << "\n";
    ofs << "iisu_dock=" << s.iisu_dock << "\n";
    ofs << "gallery_image=" << escape_val(s.gallery_image) << "\n"
        << "gallery_anchor=" << s.gallery_anchor << "\n"
        << "gallery_size=" << s.gallery_size << "\n"
        << "gallery_fill=" << s.gallery_fill << "\n";
    ofs << "widget_image=" << escape_val(s.widget_image) << "\n"
        << "image_anchor=" << s.image_anchor << "\n"
        << "image_size=" << s.image_size << "\n"
        << "image_fill=" << s.image_fill << "\n";
    ofs << "pinned_widgets=" << s.pinned_widgets << "\n";
    for (int i=0;i<kWidgetCount;i++) ofs<<"cell_"<<i<<"="<<s.widget_cells[i]<<"\n";
    ofs << "hidden_widgets=" << s.hidden_widgets << "\n";
    for (int i = 0; i < kWidgetCount; ++i)
        ofs << "widget_" << i << "=" << static_cast<int>(s.widgets[i]) << "\n";
    ofs << "dock_on_top=" << (s.dock_on_top ? 1 : 0) << "\n";
    ofs << "animated_covers=" << (s.animated_covers ? 1 : 0) << "\n";
    ofs << "corner_hints=" << (s.corner_hints ? 1 : 0) << "\n";
    ofs << "mock_mode=" << (s.mock_mode ? 1 : 0) << "\n";
    ofs << "sound_enabled=" << (s.sound_enabled ? 1 : 0) << "\n";
    ofs << "scrape_source_mode=" << s.scrape_source_mode << "\n";

    ofs << "active_folder_id=" << escape_val(st.active_folder_id) << "\n";
    ofs << "selected_item_id=" << escape_val(st.selected_item_id) << "\n";
    ofs << "selected_index=" << st.selected_index << "\n";
    ofs << "page_index=" << st.page_index << "\n";
    ofs << "docket_sub_index=" << st.docket_sub_index << "\n";
    ofs << "docket_expanded=" << (st.docket_expanded ? 1 : 0) << "\n";
    ofs << "last_launched_id=" << escape_val(st.last_launched_id) << "\n";
    ofs << "last_launched_title=" << escape_val(st.last_launched_title) << "\n";
    ofs << "last_launch_epoch=" << st.last_launch_epoch << "\n";
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();

    std::remove(final_path.c_str());
    return std::rename(tmp_path.c_str(), final_path.c_str()) == 0;
}

bool load_settings_and_state(const std::string& dir_path,
                             LauncherSettings& s,
                             SavedSessionState& st) {
    const std::string path = dir_path + "/state.ini";
    std::ifstream ifs(path);
    if (!ifs) return false;

    std::unordered_map<std::string, std::string> kv;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        kv[line.substr(0, eq)] = line.substr(eq + 1);
    }

    s.theme_mode = static_cast<ThemeMode>(std::clamp(parse_int(kv, "theme_mode", 0), 0, 2));
    s.accent_index = std::clamp(parse_int(kv, "accent_index", 0), 0, 5);
    s.surface_material = static_cast<SurfaceMaterial>(std::clamp(parse_int(kv, "surface_material", 0), 0, 1));
    s.hero_style = static_cast<HeroStyle>(std::clamp(parse_int(kv, "hero_style", 0), 0, 2));
    s.one_row_style = static_cast<OneRowStyle>(std::clamp(parse_int(kv, "one_row_style", 3), 0, 3));
    s.cursor_style = static_cast<CursorStyle>(std::clamp(parse_int(kv, "cursor_style", 0), 0, 2));
    s.grid_rows = std::clamp(parse_int(kv, "grid_rows", 2), 1, 5);
    s.page_mode = parse_bool(kv, "page_mode", true);
    s.iisu_dock = parse_bool(kv, "iisu_dock", true);
    constexpr int mask = (1 << kWidgetCount) - 1;
    s.pinned_widgets=parse_int(kv,"pinned_widgets",0)&mask;
    for (int i=0;i<kWidgetCount;i++)
        s.widget_cells[i]=std::clamp(parse_int(kv,("cell_"+std::to_string(i)).c_str(),0),0,24);
    s.hidden_widgets = std::clamp(parse_int(kv, "hidden_widgets", 0), 0, mask);
    s.gallery_image=parse_str(kv,"gallery_image","");
    s.gallery_anchor=std::clamp(parse_int(kv,"gallery_anchor",4),0,8);
    s.gallery_size=std::clamp(parse_int(kv,"gallery_size",0),0,2);
    s.gallery_fill=parse_bool(kv,"gallery_fill",true);
    s.widget_image=parse_str(kv,"widget_image","");
    s.image_anchor=std::clamp(parse_int(kv,"image_anchor",4),0,8);
    s.image_size=std::clamp(parse_int(kv,"image_size",0),0,2);
    s.image_fill=parse_bool(kv,"image_fill",true);
    WidgetOrder order{};
    int seen = 0;
    for (int i = 0; i < kWidgetCount; ++i) {
        int kind = parse_int(kv, ("widget_" + std::to_string(i)).c_str(), i>=6?i:-1);
        if (kind < 0 || kind >= kWidgetCount || (seen & (1 << kind))) break;
        order[i] = static_cast<Widget>(kind);
        seen |= 1 << kind;
    }
    s.widgets = seen == mask ? order : LauncherSettings{}.widgets;
    if (!kv.count("pinned_widgets")) {
        int count=0;
        for(auto kind:s.widgets) {
            unsigned bit=1u<<unsigned(kind);
            if (!(s.hidden_widgets&bit)) { s.pinned_widgets|=bit; if(++count==2) break; }
        }
    }
    s.dock_on_top = parse_bool(kv, "dock_on_top", false);
    s.animated_covers = parse_bool(kv, "animated_covers", true);
    s.corner_hints = parse_bool(kv, "corner_hints", true);
    s.mock_mode = parse_bool(kv, "mock_mode", s.mock_mode);
    s.sound_enabled = parse_bool(kv, "sound_enabled", true);
    s.scrape_source_mode = std::clamp(parse_int(kv, "scrape_source_mode", 0), 0, 2);

    st.active_folder_id = parse_str(kv, "active_folder_id", "");
    st.selected_item_id = parse_str(kv, "selected_item_id", "");
    st.selected_index = std::max(0, parse_int(kv, "selected_index", 0));
    st.page_index = std::max(0, parse_int(kv, "page_index", 0));
    st.docket_sub_index = std::max(0, parse_int(kv, "docket_sub_index", 0));
    st.docket_expanded = parse_bool(kv, "docket_expanded", false);
    st.last_launched_id = parse_str(kv, "last_launched_id", "");
    st.last_launched_title = parse_str(kv, "last_launched_title", "");
    st.last_launch_epoch = parse_i64(kv, "last_launch_epoch", 0);
    return true;
}

}  // namespace cocoon
