#pragma once

#include <array>

#include "core/types.hpp"

namespace cocoon {

struct ThemePalette {
    Color bg_top;
    Color bg_bottom;
    Color glass_tint;
    Color glass_rim;
    Color card_bg;
    Color pill_bg;
    Color tile_frame;
    Color tile_bg;
    Color tile_border;
    Color shadow;
    Color badge_bg;
    Color text_primary;
    Color text_secondary;
    Color accent_start;
    Color accent_end;
    Color cursor_glow;
    Color success;
    Color warning;
    Color danger;
    bool is_light = false;
};

struct AccentPreset {
    const char* name;
    Color start;
    Color end;
};

inline constexpr std::array<AccentPreset, 6> kAccentPresets = {{
    {"Cocoon Mint", Color::from_hex(0x22C993), Color::from_hex(0x4EE6B0)},
    {"Coral Glow",  Color::from_hex(0xFF6B7B), Color::from_hex(0xFF9AA5)},
    {"Breeze Blue", Color::from_hex(0x4A8FF5), Color::from_hex(0x7EC4FF)},
    {"Orchid",      Color::from_hex(0x9C6CFF), Color::from_hex(0xD29EFF)},
    {"Tangerine",   Color::from_hex(0xFF943D), Color::from_hex(0xFFC46B)},
    {"Periwinkle",  Color::from_hex(0x6C82D9), Color::from_hex(0xA6B8F2)},
}};

inline ThemePalette resolve_palette(ThemeMode mode, int accent_index) {
    int idx = accent_index % static_cast<int>(kAccentPresets.size());
    if (idx < 0) idx = 0;
    const auto& acc = kAccentPresets[static_cast<size_t>(idx)];

    ThemePalette p{};
    p.accent_start = acc.start;
    p.accent_end = acc.end;
    p.cursor_glow = acc.start;
    p.success = Color::from_hex(0x2AD89A);
    p.warning = Color::from_hex(0xF6A93B);
    p.danger  = Color::from_hex(0xFF5D73);

    switch (mode) {
        case ThemeMode::Light:
            p.is_light       = true;
            p.bg_top         = Color::from_hex(0xECEFF5);
            p.bg_bottom      = Color::from_hex(0xDFE6F0);
            p.glass_tint     = Color::from_rgba8(255, 255, 255, 214);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 250);
            p.card_bg        = Color::from_rgba8(255, 255, 255, 242);
            p.pill_bg        = Color::from_rgba8(255, 255, 255, 238);
            p.tile_frame     = Color::from_rgba8(255, 255, 255, 252);
            p.tile_bg        = Color::from_rgba8(242, 246, 252, 230);
            p.tile_border    = Color::from_rgba8(194, 206, 224, 155);
            p.shadow         = Color::from_rgba8(22, 34, 58, 36);
            p.badge_bg       = Color::from_rgba8(122, 134, 154, 56);
            p.text_primary   = Color::from_hex(0x252D3D);
            p.text_secondary = Color::from_hex(0x52617A);
            break;
        case ThemeMode::Oled:
            p.is_light       = false;
            p.bg_top         = Color::from_hex(0x000000);
            p.bg_bottom      = Color::from_hex(0x05070C);
            p.glass_tint     = Color::from_rgba8(18, 21, 28, 215);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 68);
            p.card_bg        = Color::from_rgba8(18, 21, 28, 242);
            p.pill_bg        = Color::from_rgba8(20, 24, 32, 235);
            p.tile_frame     = Color::from_rgba8(32, 38, 50, 245);
            p.tile_bg        = Color::from_rgba8(26, 30, 40, 225);
            p.tile_border    = Color::from_rgba8(255, 255, 255, 42);
            p.shadow         = Color::from_rgba8(0, 0, 0, 140);
            p.badge_bg       = Color::from_rgba8(255, 255, 255, 34);
            p.text_primary   = Color::from_hex(0xFFFFFF);
            p.text_secondary = Color::from_hex(0xA6B5CC);
            break;
        case ThemeMode::Dark:
        default:
            p.is_light       = false;
            p.bg_top         = Color::from_hex(0x181D28);
            p.bg_bottom      = Color::from_hex(0x212938);
            p.glass_tint     = Color::from_rgba8(30, 37, 52, 206);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 76);
            p.card_bg        = Color::from_rgba8(30, 37, 50, 238);
            p.pill_bg        = Color::from_rgba8(34, 42, 58, 232);
            p.tile_frame     = Color::from_rgba8(44, 54, 72, 248);
            p.tile_bg        = Color::from_rgba8(38, 46, 64, 226);
            p.tile_border    = Color::from_rgba8(255, 255, 255, 52);
            p.shadow         = Color::from_rgba8(6, 10, 18, 96);
            p.badge_bg       = Color::from_rgba8(255, 255, 255, 36);
            p.text_primary   = Color::from_hex(0xF7FAFF);
            p.text_secondary = Color::from_hex(0xA9B8CF);
            break;
    }
    return p;
}

}  // namespace cocoon
