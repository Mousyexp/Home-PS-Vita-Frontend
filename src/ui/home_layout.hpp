#pragma once

#include <algorithm>
#include <array>
#include "core/types.hpp"

namespace cocoon {

enum class Shortcut { Widgets, Apps, Games, Trophies, Friends, Search, Silk, Log, Picnic, Settings };

struct DockItem {
    Shortcut action;
    const char* label;
    const char* texture;
    const char* selected;
    const char* fallback;
    uint32_t color;
};

inline constexpr DockItem kApps{Shortcut::Apps, "Apps", "iisu_apps", "iisu_apps_sel", "apps", 0xF84D53};
inline constexpr DockItem kSearch{Shortcut::Search, "Search", "iisu_search", "iisu_search_sel", "search", 0x4A98FF};
inline constexpr std::array<DockItem, 6> kIisuDock{{
    {Shortcut::Widgets, "Home", "iisu_home", "iisu_home_sel", "home", 0x9861FF},
    kApps,
    {Shortcut::Games, "Games", "iisu_rom", "iisu_rom_sel", "gamepad", 0x11B6EA},
    {Shortcut::Trophies, "Trophies", "iisu_retro", "iisu_retro_sel", "trophy", 0xFFAD2C},
    {Shortcut::Friends, "Friends", "iisu_friends", "iisu_friends_sel", "share", 0x28D395},
    kSearch,
}};
inline constexpr std::array<DockItem, 6> kPodDock{{
    kApps, kSearch,
    {Shortcut::Silk, "Silk Pod", "pod_silk", nullptr, "silk_store", 0xFF8A34},
    {Shortcut::Log, "Log Pod", "pod_log", nullptr, "logpod", 0x4A98FF},
    {Shortcut::Picnic, "Picnic", "pod_picnic", nullptr, "picnic", 0xFF6B8B},
    {Shortcut::Settings, "Settings", "pod_settings", nullptr, "settings", 0x22C993},
}};

inline const auto& dock_items(bool iisu) { return iisu ? kIisuDock : kPodDock; }
inline Rect dock_rect(bool top) { return {294, top ? 10.f : 482.f, 372, 52}; }
inline int dock_hit(Rect r, Vec2 p) {
    if (!r.contains(p.x, p.y) || r.w <= 0) return -1;
    return std::clamp(static_cast<int>((p.x - r.x) * kIisuDock.size() / r.w), 0, 5);
}

inline const char* battery_art(int percent, bool charging) {
    if (charging) {
        if (percent >= 100) return "iisu_battery_100_charged";
        if (percent >= 80) return "iisu_battery_charging_80";
        if (percent >= 50) return "iisu_battery_charging_50";
        return percent >= 30 ? "iisu_battery_charging_30" : "iisu_battery_charging_10";
    }
    if (percent >= 95) return "iisu_battery_100";
    if (percent >= 70) return "iisu_battery_80";
    if (percent >= 40) return "iisu_battery_50";
    return percent >= 15 ? "iisu_battery_20" : "iisu_battery_10";
}

inline bool widget_hidden(const LauncherSettings& settings, Widget kind) {
    return (settings.hidden_widgets & (1u << static_cast<unsigned>(kind))) != 0;
}
inline Rect widget_rect(int slot) {
    return {34.f + 302.f * (slot % 3), 137.f + 174.f * (slot / 3), 288, 158};
}
inline Rect pinned_rect(bool top, int slot) {
    return {598.f + 176.f * slot, top ? 82.f : 70.f, 166, 104};
}

enum class Shelf { Apps, Games, Trophies, Favorites };
inline bool on_shelf(const GameItem& game, Shelf shelf) {
    if (game.is_folder) return false;
    switch (shelf) {
        case Shelf::Apps: return true;
        case Shelf::Games: return game.platform != PlatformKind::Homebrew;
        case Shelf::Trophies: return game.platform == PlatformKind::PsVita || game.trophies_total > 0;
        case Shelf::Favorites: return game.favorite;
    }
    return false;
}

// Wrap vertically within the column, including an incomplete final row.
inline int move_row(int pos, int count, int columns, int direction) {
    if (count < 1) return 0;
    const int column = pos % columns;
    const int next = pos + direction * columns;
    if (next < 0) return column + (count - 1 - column) / columns * columns;
    return next < count ? next : column;
}
}  // namespace cocoon
