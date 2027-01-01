#pragma once

#include <algorithm>
#include <array>
#include "core/types.hpp"

namespace cocoon {

enum class Shortcut { Widgets, Apps, Games, Trophies, Notifications, Search, Silk, Log, Picnic, Settings };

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
inline constexpr std::array<DockItem, 5> kIisuDock{{
    {Shortcut::Widgets, "Home", "home_mark", "home_mark", "home", 0x9861FF},
    kApps,
    {Shortcut::Games, "Games", "iisu_rom", "iisu_rom_sel", "gamepad", 0x11B6EA},
    {Shortcut::Trophies, "Trophies", "iisu_retro", "iisu_retro_sel", "trophy", 0xFFAD2C},
    kSearch,
}};
inline constexpr std::array<DockItem, 6> kPodDock{{
    kApps, kSearch,
    {Shortcut::Silk, "Silk Pod", "pod_silk", nullptr, "silk_store", 0xFF8A34},
    {Shortcut::Log, "Log Pod", "pod_log", nullptr, "logpod", 0x4A98FF},
    {Shortcut::Picnic, "Picnic", "pod_picnic", nullptr, "picnic", 0xFF6B8B},
    {Shortcut::Settings, "Settings", "pod_settings", nullptr, "settings", 0x22C993},
}};

inline const DockItem* dock_items(bool iisu) { return iisu ? kIisuDock.data() : kPodDock.data(); }
inline int dock_count(bool iisu) { return iisu?5:6; }
inline Rect dock_rect(bool top) { return {280, top ? 1.f : 468.f, 400, 72}; }
inline int dock_hit(Rect r, Vec2 p, bool iisu=true) {
    if (!r.contains(p.x, p.y) || r.w <= 0) return -1;
    return std::clamp(static_cast<int>((p.x - r.x) * dock_count(iisu) / r.w), 0, dock_count(iisu)-1);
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
    return {27.f + 153.f * slot, 342, 141, 132};
}
inline Rect pinned_rect(bool top, int slot) {
    return {598.f + 176.f * slot, top ? 82.f : 70.f, 166, 104};
}

// Every widget occupies cells in the same 8-by-3 grid as the system tiles.
struct HomeGrid {
    std::array<int,24> cells{}; // -1 free, -2-index widget, nonnegative library index
    std::array<Rect,kWidgetCount> boxes{};
    int capacity=24;
    static Rect cell(int n,float y) { return {25.f+n%8*115,y+78+n/8*130,105,105}; }
    explicit HomeGrid(const LauncherSettings& s,float y=0) {
        cells.fill(-1);
        unsigned enabled=s.pinned_widgets;
        // A fresh profile starts with just two cards. Removing a card leaves
        // space for an icon instead of silently enabling the next widget.
        if (!enabled) enabled=3;
        int left=0;
        for(auto kind:s.widgets)if((enabled&(1u<<int(kind))) && !widget_hidden(s,kind))++left;
        // User positions have priority over automatic placement.
        for(int pass=0;pass<2;pass++) for(int i=0;i<kWidgetCount;i++) {
            Widget k=s.widgets[i];
            int id=int(k), pos=s.widget_cells[id]-1;
            if (!(enabled&(1u<<id)) || widget_hidden(s,k) || (pos<0)!=(pass==1)) continue;
            bool image=k==Widget::Image || k==Widget::Gallery;
            int size=k==Widget::Gallery?s.gallery_size:s.image_size;
            int cols=image?(size==1?1:2):(k==Widget::Continue || k==Widget::Return || k==Widget::Favorites?2:1);
            int rows=image && size==2?2:1;
            --left;
            if(capacity-cols*rows<=left)cols=rows=1;
            if(pos<0) pos=i==0?2:i==1?12:(i*5)%24;
            for(int attempt=0;attempt<48;attempt++) {
                if(attempt==24) rows=cols=1;
                int a=(pos+attempt)%24;
                if(a%8+cols>8 || a/8+rows>3) continue;
                bool free=true;
                for(int r=0;r<rows;r++) for(int x=0;x<cols;x++) free &= cells[a+r*8+x]==-1;
                if(!free) continue;
                for(int r=0;r<rows;r++) for(int x=0;x<cols;x++) cells[a+r*8+x]=-2-i;
                boxes[i]=cell(a,y);
                boxes[i].w+=(cols-1)*115;
                boxes[i].h+=(rows-1)*130;
                capacity-=cols*rows;
                break;
            }
        }
        int index=0;
        for(auto& slot:cells) if(slot==-1) slot=index++;
    }
    int position(int index) const {
        for(int i=0;i<24;i++) if(cells[i]==index%capacity) return i;
        return 0;
    }
};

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
