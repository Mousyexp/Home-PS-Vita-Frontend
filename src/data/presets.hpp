#pragma once

#include <string>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

struct HomePreset {
    std::string name;
    ThemeMode theme_mode = ThemeMode::Dark;
    int accent_index = 0;
    SurfaceMaterial surface_material = SurfaceMaterial::Glass;
    HeroStyle hero_style = HeroStyle::Vignette;
    OneRowStyle one_row_style = OneRowStyle::Docket;
    int grid_rows = 2;
    bool dock_on_top = false;
};

std::vector<HomePreset> default_home_presets();
std::vector<HomePreset> load_home_presets(const std::string& data_root);
bool save_home_presets(const std::string& data_root, const std::vector<HomePreset>& presets);

void apply_preset_to_settings(const HomePreset& preset, LauncherSettings& settings);
HomePreset capture_preset_from_settings(const std::string& name, const LauncherSettings& settings);

}  // namespace cocoon
