#pragma once

#include <optional>
#include <string>
#include <vector>

#include "core/types.hpp"
#include "ui/theme.hpp"

namespace cocoon {

struct CustomThemeDef {
    std::string id;          // Folder name under themes/
    std::string name;
    std::string author;
    std::string version;
    std::string root_dir;
    std::string wallpaper_main_path;

    std::optional<ThemeMode> theme_mode;
    std::optional<Color> bg_top;
    std::optional<Color> bg_bottom;
    std::optional<Color> card_bg;
    std::optional<Color> tile_bg;
    std::optional<Color> tile_border;
    std::optional<Color> text_primary;
    std::optional<Color> text_secondary;
    std::optional<Color> accent_start;
    std::optional<Color> accent_end;

    std::optional<SurfaceMaterial> surface_material;
    std::optional<HeroStyle> hero_style;
    std::optional<bool> dock_on_top;
    std::optional<bool> corner_hints;
};

// Parse a Cocoon theme.json string (compatible with Cocoon Shell Theme JSON Reference).
bool parse_cocoon_theme_json(const std::string& json_text,
                             const std::string& theme_dir,
                             const std::string& theme_id,
                             CustomThemeDef& out);

// Scan <data_root>/themes/*/theme.json for installed modular themes.
std::vector<CustomThemeDef> scan_custom_themes(const std::string& data_root);

// Overlay a loaded CustomThemeDef onto a resolved ThemePalette.
void apply_custom_theme_palette(const CustomThemeDef& theme, ThemePalette& pal);

}  // namespace cocoon
