#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace cocoon {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Rect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;

    bool contains(float px, float py) const {
        return px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

struct Color {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    static constexpr Color from_rgba8(uint8_t r8, uint8_t g8, uint8_t b8, uint8_t a8 = 255) {
        return {r8 / 255.0f, g8 / 255.0f, b8 / 255.0f, a8 / 255.0f};
    }
    static constexpr Color from_hex(uint32_t rgb, float alpha = 1.0f) {
        return {
            ((rgb >> 16) & 0xFF) / 255.0f,
            ((rgb >> 8) & 0xFF) / 255.0f,
            (rgb & 0xFF) / 255.0f,
            alpha,
        };
    }
    constexpr Color with_alpha(float na) const { return {r, g, b, na}; }

    uint32_t to_abgr8() const {
        auto clamp8 = [](float v) -> uint32_t {
            if (v <= 0.0f) return 0;
            if (v >= 1.0f) return 255;
            return static_cast<uint32_t>(v * 255.0f + 0.5f);
        };
        return (clamp8(a) << 24) | (clamp8(b) << 16) | (clamp8(g) << 8) | clamp8(r);
    }
};

enum class SurfaceMaterial {
    Glass,  // Cached low-res Kawase blur + rim highlight
    Solid,  // Performance option: translucent solid card (zero blur pass)
};

enum class ThemeMode {
    Dark,
    Light,
    Oled,
};

enum class OneRowStyle {
    Standard,
    Carousel,
    CoverFlow,
    Docket,  // XMB-inspired single row with downward folder expansion
};

enum class HeroStyle {
    Vignette,
    Fullscreen,
    None,
};

enum class CursorStyle {
    Animated,
    Outlined,
    Corner,
};

enum class TextAlign {
    Left,
    Center,
    Right,
};

enum class PlatformKind {
    PsVita,
    Homebrew,
    Psp,
    Ps1,
    Gba,
    Snes,
    Nes,
    N64,
    GbGbc,
    Genesis,
    Nds,
    N3ds,
    Dreamcast,
    Pico8,
    Other,
};

enum class LaunchBackend {
    VitaApp = 0,
    AdrenalineBubble = 1,
    AdrenalineAutorun = 2,
    RetroArch = 3,
    Emu4VitaPlus = 4,
    MockSimulated = 5,
    DaedalusX64 = 6,
    Flycast = 7,
    DSVita = 8,
    Fake08 = 9,
    Azahar = 10,
    EmbeddedGba = 11,
    EmbeddedGb = 12,
    EmbeddedConsole = 13,
};

struct GameItem {
    std::string id;              // Unique stable key (TitleID or platform:path)
    std::string title;
    std::string subtitle;        // Platform / version / developer
    std::string description;
    std::string release_year;
    std::string genre;
    PlatformKind platform = PlatformKind::PsVita;
    LaunchBackend backend = LaunchBackend::VitaApp;

    std::string title_id;        // 9-char Vita/Bubble TitleID when applicable
    std::string rom_path;        // Path to ISO/CSO/PBP/ROM
    std::string core_name;       // Libretro / Emu4Vita++ core name

    std::string cover_path;      // Real/scraped icon0/cover PNG or JPG path
    std::string hero_path;       // Real/scraped banner/fanart PNG or JPG path
    std::string logo_path;       // Scraped LaunchBox Clear Logo PNG path
    std::string screenshot_path; // Scraped gameplay screenshot JPG/PNG path
    std::string developer;       // Scraped developer studio
    std::string publisher;       // Scraped publisher
    std::string scrape_source;   // "IGDB", "LaunchBox DB", "IGDB + LaunchBox"
    Color accent_color = Color::from_hex(0x4F8EF7);

    int playtime_seconds = 0;
    int trophies_earned = 0;
    int trophies_total = 0;
    bool favorite = false;
    bool completed = false;
    bool is_folder = false;
    std::string folder_id;       // If is_folder==true, references FolderItem::id
    uint8_t adrenaline_driver = 0;    // 0=NP9660, 1=Inferno, 2=March33
    uint8_t adrenaline_cpu = 0;       // 0=Default, 6=333/166 MHz
    uint8_t adrenaline_high_mem = 0;  // 0=Default, 1=Enable, 2=Disable
};

struct FolderItem {
    std::string id;
    std::string name;
    PlatformKind platform_filter = PlatformKind::Other;
    bool smart = true;
    Color badge_color = Color::from_hex(0x5E9BFF);
    std::string icon_name = "folder";
    std::vector<std::string> item_ids;  // GameItem::id entries
};

enum class ReturnPluginStatus {
    None,
    VitaAutoLauncher,
    ReturnToLauncher,
    ConflictBothInstalled,  // Never allow both at once!
};

// Values are persisted in state.ini. Only append new widget kinds.
enum class Widget { Continue, Favorites, Playtime, Library, System, Gallery, Image, Return, Clock, Calendar, Achievements, Tasks, Music, Battery, Shuffle, Weather, Alerts, Count };
inline constexpr int kWidgetCount = static_cast<int>(Widget::Count);
using WidgetOrder = std::array<Widget, kWidgetCount>;

struct LauncherSettings {
    bool iisu_dock = true;
    WidgetOrder widgets{Widget::Continue, Widget::Favorites, Widget::Playtime,
                        Widget::Library, Widget::System, Widget::Gallery,
                        Widget::Image, Widget::Return, Widget::Clock, Widget::Calendar,
                        Widget::Achievements, Widget::Tasks, Widget::Music, Widget::Battery, Widget::Shuffle, Widget::Weather, Widget::Alerts};
    std::string widget_image, gallery_image;
    int gallery_anchor=4, gallery_size=0;
    bool gallery_fill=true;
    int image_anchor = 4;
    int image_size = 0;
    bool image_fill = true;
    // Zero is automatic. Explicit positions use one-based cell numbers.
    std::array<int,kWidgetCount> widget_cells{};
    unsigned pinned_widgets = 0;
    unsigned hidden_widgets = 0; // by kind, independent of display order
    ThemeMode theme_mode = ThemeMode::Light;  // Cocoon flagship crisp light tactile look (Dark & OLED selectable)
    int accent_index = 0;
    SurfaceMaterial surface_material = SurfaceMaterial::Glass;
    HeroStyle hero_style = HeroStyle::Vignette;
    OneRowStyle one_row_style = OneRowStyle::Docket;
    CursorStyle cursor_style = CursorStyle::Animated;
    int grid_rows = 2;              // 1..5 rows (2 default on single-screen)
    bool page_mode = true;          // Page mode vs continuous scroll
    bool dock_on_top = false;
    bool animated_covers = true;
    bool corner_hints = true;
    bool mock_mode = false;
    bool sound_enabled = true;
    int scrape_source_mode = 0;     // 0=IGDB+LaunchBox, 1=IGDB Only, 2=LaunchBox Only
};

struct SavedSessionState {
    std::string active_folder_id;   // Empty = Home root
    std::string selected_item_id;
    int selected_index = 0;
    int page_index = 0;
    int docket_sub_index = 0;
    bool docket_expanded = false;
    std::string last_launched_id;
    std::string last_launched_title;
    int64_t last_launch_epoch = 0;
};

inline const char* platform_short_name(PlatformKind p) {
    switch (p) {
        case PlatformKind::PsVita:    return "PS Vita";
        case PlatformKind::Homebrew:  return "Homebrew";
        case PlatformKind::Psp:       return "PSP";
        case PlatformKind::Ps1:       return "PS1";
        case PlatformKind::Gba:       return "GBA";
        case PlatformKind::Snes:      return "SNES";
        case PlatformKind::Nes:       return "NES";
        case PlatformKind::N64:       return "N64";
        case PlatformKind::GbGbc:     return "GB/GBC";
        case PlatformKind::Genesis:   return "Genesis";
        case PlatformKind::Nds:       return "NDS";
        case PlatformKind::N3ds:      return "3DS";
        case PlatformKind::Dreamcast: return "Dreamcast";
        case PlatformKind::Pico8:     return "PICO-8";
        default:                      return "Other";
    }
}

inline const char* platform_icon_name(PlatformKind p) {
    switch (p) {
        case PlatformKind::PsVita:    return "psvita";
        case PlatformKind::Homebrew:  return "gamepad";
        case PlatformKind::Psp:       return "psp";
        case PlatformKind::Ps1:       return "ps1";
        case PlatformKind::Gba:       return "gba";
        case PlatformKind::Snes:      return "snes";
        case PlatformKind::Nes:       return "nes";
        case PlatformKind::N64:       return "n64";
        case PlatformKind::GbGbc:     return "gbc";
        case PlatformKind::Genesis:   return "genesis";
        case PlatformKind::Nds:       return "nds";
        case PlatformKind::N3ds:      return "n3ds";
        case PlatformKind::Dreamcast: return "dreamcast";
        case PlatformKind::Pico8:     return "pico8";
        default:                      return "gamepad";
    }
}

}  // namespace cocoon
