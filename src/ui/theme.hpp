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
    Color tile_bg;
    Color tile_border;
    Color text_primary;
    Color text_secondary;
    Color accent_start;
    Color accent_end;
    Color success;
    Color warning;
    Color danger;
};

struct AccentPreset {
    const char* name;
    Color start;
    Color end;
};

inline constexpr std::array<AccentPreset, 6> kAccentPresets = {{
    {"Breeze",    Color::from_hex(0x4F8EF7), Color::from_hex(0x7EC4FF)},
    {"Coral",     Color::from_hex(0xF26A8D), Color::from_hex(0xFF9F87)},
    {"Mint",      Color::from_hex(0x36C9A5), Color::from_hex(0x88F0D2)},
    {"Orchid",    Color::from_hex(0x9E6CF2), Color::from_hex(0xD89EFF)},
    {"Sunflower", Color::from_hex(0xF2B23B), Color::from_hex(0xFFE07D)},
    {"Slate",     Color::from_hex(0x7B8FB8), Color::from_hex(0xB4C5E4)},
}};

inline ThemePalette resolve_palette(ThemeMode mode, int accent_index) {
    int idx = accent_index % static_cast<int>(kAccentPresets.size());
    if (idx < 0) idx = 0;
    const auto& acc = kAccentPresets[static_cast<size_t>(idx)];

    ThemePalette p{};
    p.accent_start = acc.start;
    p.accent_end = acc.end;
    p.success = Color::from_hex(0x48D18E);
    p.warning = Color::from_hex(0xF5B642);
    p.danger  = Color::from_hex(0xF0566A);

    switch (mode) {
        case ThemeMode::Light:
            p.bg_top         = Color::from_hex(0xE8EFFB);
            p.bg_bottom      = Color::from_hex(0xD2DDF2);
            p.glass_tint     = Color::from_rgba8(248, 250, 255, 138);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 215);
            p.card_bg        = Color::from_rgba8(255, 255, 255, 224);
            p.tile_bg        = Color::from_rgba8(255, 255, 255, 200);
            p.tile_border    = Color::from_rgba8(140, 160, 198, 120);
            p.text_primary   = Color::from_hex(0x182033);
            p.text_secondary = Color::from_hex(0x52607A);
            break;
        case ThemeMode::Oled:
            p.bg_top         = Color::from_hex(0x000000);
            p.bg_bottom      = Color::from_hex(0x06080E);
            p.glass_tint     = Color::from_rgba8(14, 16, 24, 150);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 76);
            p.card_bg        = Color::from_rgba8(14, 16, 22, 232);
            p.tile_bg        = Color::from_rgba8(22, 25, 34, 215);
            p.tile_border    = Color::from_rgba8(255, 255, 255, 42);
            p.text_primary   = Color::from_hex(0xF6F8FF);
            p.text_secondary = Color::from_hex(0x9BA6C2);
            break;
        case ThemeMode::Dark:
        default:
            p.bg_top         = Color::from_hex(0x121829);
            p.bg_bottom      = Color::from_hex(0x1C2845);
            p.glass_tint     = Color::from_rgba8(22, 30, 52, 138);
            p.glass_rim      = Color::from_rgba8(255, 255, 255, 96);
            p.card_bg        = Color::from_rgba8(24, 32, 54, 228);
            p.tile_bg        = Color::from_rgba8(32, 42, 70, 210);
            p.tile_border    = Color::from_rgba8(255, 255, 255, 58);
            p.text_primary   = Color::from_hex(0xF4F7FF);
            p.text_secondary = Color::from_hex(0xA4B2D1);
            break;
    }
    return p;
}

}  // namespace cocoon
