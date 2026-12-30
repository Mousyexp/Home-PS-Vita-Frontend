#include "data/presets.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace cocoon {

std::vector<HomePreset> default_home_presets() {
    return {
        {"Classic 2-Row Glass", ThemeMode::Dark, 0, SurfaceMaterial::Glass,
         HeroStyle::Vignette, OneRowStyle::Docket, 2, false},
        {"XMB Docket (Dark)", ThemeMode::Dark, 3, SurfaceMaterial::Glass,
         HeroStyle::Fullscreen, OneRowStyle::Docket, 1, false},
        {"OLED Cover Flow (Fast)", ThemeMode::Oled, 2, SurfaceMaterial::Solid,
         HeroStyle::Vignette, OneRowStyle::CoverFlow, 1, false},
        {"Daylight Top-Dock", ThemeMode::Light, 1, SurfaceMaterial::Solid,
         HeroStyle::Vignette, OneRowStyle::Carousel, 2, true},
    };
}

std::vector<HomePreset> load_home_presets(const std::string& data_root) {
    auto list = default_home_presets();
    std::ifstream ifs(data_root + "/presets.ini");
    if (!ifs) return list;

    std::vector<HomePreset> parsed;
    std::string line;
    while (std::getline(ifs, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        // Format: name|theme|accent|surface|hero|onerow|rows|docktop
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, '|')) cols.push_back(item);
        if (cols.size() < 8) continue;
        try {
            HomePreset p;
            p.name = cols[0];
            p.theme_mode = static_cast<ThemeMode>(std::clamp(std::stoi(cols[1]), 0, 2));
            p.accent_index = std::clamp(std::stoi(cols[2]), 0, 5);
            p.surface_material = static_cast<SurfaceMaterial>(std::clamp(std::stoi(cols[3]), 0, 1));
            p.hero_style = static_cast<HeroStyle>(std::clamp(std::stoi(cols[4]), 0, 2));
            p.one_row_style = static_cast<OneRowStyle>(std::clamp(std::stoi(cols[5]), 0, 3));
            p.grid_rows = std::clamp(std::stoi(cols[6]), 1, 5);
            p.dock_on_top = (std::stoi(cols[7]) != 0);
            parsed.push_back(std::move(p));
        } catch (...) {
            continue;
        }
    }
    return parsed.empty() ? list : parsed;
}

bool save_home_presets(const std::string& data_root, const std::vector<HomePreset>& presets) {
    std::error_code ec;
    std::filesystem::create_directories(data_root, ec);
    const std::string tmp = data_root + "/presets.ini.tmp";
    const std::string dst = data_root + "/presets.ini";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    for (const auto& p : presets) {
        std::string safe = p.name;
        for (char& c : safe) if (c == '|' || c == '\n' || c == '\r') c = ' ';
        ofs << safe << '|'
            << static_cast<int>(p.theme_mode) << '|'
            << p.accent_index << '|'
            << static_cast<int>(p.surface_material) << '|'
            << static_cast<int>(p.hero_style) << '|'
            << static_cast<int>(p.one_row_style) << '|'
            << p.grid_rows << '|'
            << (p.dock_on_top ? 1 : 0) << '\n';
    }
    ofs.flush();
    if (!ofs.good()) return false;
    ofs.close();
    std::remove(dst.c_str());
    return std::rename(tmp.c_str(), dst.c_str()) == 0;
}

void apply_preset_to_settings(const HomePreset& preset, LauncherSettings& settings) {
    settings.theme_mode = preset.theme_mode;
    settings.accent_index = preset.accent_index;
    settings.surface_material = preset.surface_material;
    settings.hero_style = preset.hero_style;
    settings.one_row_style = preset.one_row_style;
    settings.grid_rows = preset.grid_rows;
    settings.dock_on_top = preset.dock_on_top;
}

HomePreset capture_preset_from_settings(const std::string& name, const LauncherSettings& settings) {
    HomePreset p;
    p.name = name;
    p.theme_mode = settings.theme_mode;
    p.accent_index = settings.accent_index;
    p.surface_material = settings.surface_material;
    p.hero_style = settings.hero_style;
    p.one_row_style = settings.one_row_style;
    p.grid_rows = settings.grid_rows;
    p.dock_on_top = settings.dock_on_top;
    return p;
}

}  // namespace cocoon
