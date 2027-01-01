#include "ui/launcher_app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>

#include "core/config.hpp"
#include "data/adrenaline_boot.hpp"
#include "data/state_store.hpp"
#include "net/http_client.hpp"
#include "platform/return_plugins.hpp"

namespace cocoon {

namespace {

float damp(float cur, float target, float speed, float dt) {
    float t = 1.0f - std::exp(-speed * dt);
    return cur + (target - cur) * t;
}

std::string format_playtime(int64_t seconds) {
    if (seconds <= 0) return "Unplayed";
    int hrs = seconds / 3600;
    int mins = (seconds % 3600) / 60;
    char buf[32]{};
    if (hrs > 0) std::snprintf(buf, sizeof(buf), "%dh %02dm", hrs, mins);
    else std::snprintf(buf, sizeof(buf), "%dm", std::max(1, mins));
    return buf;
}

const char* one_row_style_name(OneRowStyle s) {
    switch (s) {
        case OneRowStyle::Standard:  return "Standard";
        case OneRowStyle::Carousel:  return "Carousel";
        case OneRowStyle::CoverFlow: return "Cover Flow";
        case OneRowStyle::Docket:    return "Docket (XMB)";
    }
    return "Standard";
}

const char* hero_style_name(HeroStyle s) {
    switch (s) {
        case HeroStyle::Vignette:   return "Vignette";
        case HeroStyle::Fullscreen: return "Fullscreen";
        case HeroStyle::None:       return "None";
    }
    return "Vignette";
}

const char* theme_mode_name(ThemeMode m) {
    switch (m) {
        case ThemeMode::Dark:  return "Dark";
        case ThemeMode::Light: return "Light";
        case ThemeMode::Oled:  return "OLED";
    }
    return "Dark";
}

const char* cursor_style_name(CursorStyle s) {
    switch (s) {
        case CursorStyle::Animated: return "Animated Glow";
        case CursorStyle::Outlined: return "Solid Outline";
        case CursorStyle::Corner:   return "Corner Brackets";
    }
    return "Animated Glow";
}

Color grade_color(TrophyGrade g) {
    switch (g) {
        case TrophyGrade::Platinum: return Color::from_hex(0x9BC8FF);
        case TrophyGrade::Gold:     return Color::from_hex(0xF5C242);
        case TrophyGrade::Silver:   return Color::from_hex(0xC6D0DF);
        case TrophyGrade::Bronze:   return Color::from_hex(0xD68A59);
    }
    return Color::from_hex(0xD68A59);
}

}  // namespace

LauncherApp::LauncherApp(IPlatform& platform, IRenderer& renderer)
    : platform_(platform), renderer_(renderer) {}

LauncherApp::~LauncherApp() { shutdown(); }

ThemePalette LauncherApp::active_palette() const {
    ThemePalette pal = resolve_palette(settings_.theme_mode, settings_.accent_index);
    if (active_custom_theme_idx_ >= 0 &&
        active_custom_theme_idx_ < static_cast<int>(custom_themes_.size())) {
        apply_custom_theme_palette(custom_themes_[static_cast<size_t>(active_custom_theme_idx_)], pal);
    }
    return pal;
}

void LauncherApp::refresh_selected_trophies() {
    const auto* sel = selected_item();
    if (!sel || sel->is_folder) {
        cached_trophy_game_id_.clear();
        cached_trophies_ = TrophySetSummary{};
        return;
    }
    if (cached_trophy_game_id_ == sel->id) return;
    cached_trophy_game_id_ = sel->id;
    cached_trophies_ = load_trophies_for_game(*sel, platform_.data_root(),
                                              settings_.mock_mode || library_.using_mock_data);
}

void LauncherApp::merge_custom_folders_into_library() {
    for (const auto& cf : custom_folders_) {
        if (library_.find_folder(cf.id)) continue;
        library_.folders.push_back(cf);

        GameItem tile;
        tile.id = cf.id;
        tile.title = cf.name;
        tile.subtitle = std::to_string(cf.item_ids.size()) + (cf.item_ids.size() == 1 ? " custom title" : " custom titles");
        tile.description = "Custom manual folder saved in folders.ini.";
        tile.platform = PlatformKind::Other;
        tile.accent_color = cf.badge_color;
        tile.cover_path = platform_.asset_root() + "/placeholders/cover_gba_violet.png";
        tile.hero_path = platform_.asset_root() + "/placeholders/hero_gba_violet.png";
        tile.is_folder = true;
        tile.folder_id = cf.id;
        library_.home_items.push_back(std::move(tile));
    }
}

void LauncherApp::preload_core_assets() {
    // Load ALL real ripped Cocoon UI art, 11 3D folders, animated Grub frames, pod backdrops & logos, wallpapers, and 105 vector icons!
    const std::string ui_dir = platform_.asset_root() + "/ui/";
    static constexpr const char* kUiNames[] = {
        "iconbg", "iconshadow", "cocoon_logo",
        "pod_log", "pod_picnic", "pod_settings", "pod_silk", "pod_flutter", "pod_leaflet",
        "newfolder", "cursor_outlined", "cursor_corners",
        "sliderhandle", "editbadge", "emptydock",
        "silk_bg", "silk_logo", "log_bg", "log_logo",
        "picnic_bg", "picnic_logo", "settings_bg", "settings_logo",
        "grubwalk_0", "grubwalk_1", "grubwalk_2", "grubwalk_3", "grubwalk_4",
        // Real ripped iiSU toolbar icons, shoulder badges, and All Apps / Search art
        "iisu_apps", "iisu_apps_sel", "iisu_search", "iisu_search_sel",
        "iisu_home", "iisu_home_sel", "iisu_friends", "iisu_friends_sel",
        "iisu_rom", "iisu_rom_sel", "iisu_retro", "iisu_retro_sel",
        // Shared window illustrations and controls from iiSU.
        "iisu_back", "iisu_bell_icon", "iisu_camera", "iisu_card_dark",
        "iisu_card_light", "iisu_clear", "iisu_clock", "iisu_controller",
        "iisu_detail_dark", "iisu_detail_light", "iisu_flat_friends", "iisu_games_hero_dark",
        "iisu_games_hero_light", "iisu_home_hero_dark", "iisu_home_hero_light", "iisu_keyboard",
        "iisu_layout_dark", "iisu_layout_light", "iisu_no_console_icon",
        "iisu_no_folder_icon", "iisu_no_rom_icon", "iisu_platforms_dark", "iisu_platforms_light",
        "iisu_play", "iisu_scraper_folder", "iisu_source_dark",
        "iisu_source_light", "iisu_stack_dark", "iisu_stack_light", "iisu_theme_dark",
        "iisu_theme_light", "iisu_wifi",
        "iisu_lb", "iisu_rb",
        "iisu_flat_home", "iisu_flat_apps", "iisu_flat_rom", "iisu_flat_retro",
        "iisu_battery_10", "iisu_battery_20", "iisu_battery_50", "iisu_battery_80", "iisu_battery_100",
        "iisu_battery_charging_10", "iisu_battery_charging_30", "iisu_battery_charging_50",
        "iisu_battery_charging_80", "iisu_battery_100_charged",
        "iisu_apps_hero_light", "iisu_apps_hero_dark",
        "iisu_dots_light", "iisu_dots_dark",
    };
    for (const char* name : kUiNames) {
        TextureId t = renderer_.load_texture_png(ui_dir + name + ".png");
        if (t != kInvalidTexture) ui_cache_[name] = t;
    }

    const std::string fold_dir = ui_dir + "folders/";
    static constexpr const char* kFolders[] = {
        "folder_mint", "folder_coral", "folder_breeze", "folder_dawn", "folder_obsidian",
        "folder_orchid", "folder_slate", "folder_stormy", "folder_sunflower", "folder_wisteria",
        "folder_cloud",
    };
    for (const char* fn : kFolders) {
        TextureId t = renderer_.load_texture_png(fold_dir + fn + ".png");
        if (t != kInvalidTexture) ui_cache_[fn] = t;
    }

    const std::string wp_dir = platform_.asset_root() + "/placeholders/";
    static constexpr const char* kWallpapers[] = {"wallpaper_light", "wallpaper_dark", "wallpaper_mint"};
    for (const char* wp : kWallpapers) {
        TextureId t = renderer_.load_texture_png(wp_dir + wp + ".png");
        if (t != kInvalidTexture) ui_cache_[wp] = t;
    }

    static constexpr const char* kIcons[] = {
        // Navigation, Status Bar & UI Chrome
        "home", "apps", "search", "settings", "folder", "sub_folder",
        "star", "star_outline", "heart", "play", "playcircle", "info",
        "clock", "stopwatch", "trophy", "logpod", "picnic", "silk_store", "pods",
        "back", "close", "check", "add", "sort", "alphabetical",
        "zoom", "zoom_in", "zoom_out", "edit", "trash", "hide", "show",
        "lock", "save", "refresh", "reload", "download", "scrape", "grub",
        "scrub_silk", "thumbs_up", "share", "menu", "list", "grid", "grid_layout",
        "rows", "single_row", "carousel", "cover_flow", "hero", "dock",
        "theme", "palette", "appearance", "surface_material", "cursor",
        "cursor_pickup", "cursor_place", "sun", "moon", "cloud", "cloud_done",
        "warning", "config", "gamepad", "handheld", "emulator", "retroarch",
        "igdb", "launchbox", "steamgriddb", "retroachievements", "cocoon",
        "wifi", "wifi_medium", "wifi_low", "no_internet",
        "battery", "battery_75", "battery_50", "battery_25", "battery_charging",
        "volume", "volume_medium", "volume_low", "volume_mute",
        "arrow_left", "arrow_right", "fullscreen", "wallpaper",
        // Platforms
        "psvita", "psp", "ps1", "gba", "gb", "gbc", "snes", "nes",
        "n64", "genesis", "nds", "n3ds", "dreamcast", "pico8",
    };
    for (const char* ic : kIcons) {
        TextureId t = renderer_.load_texture_png(platform_.asset_root() + "/icons/" + ic + ".png");
        if (t != kInvalidTexture) icon_cache_[ic] = t;
    }
}

TextureId LauncherApp::get_folder_texture(const GameItem& item) {
    // Map every smart/custom folder to its authentic ripped 3D puffy Cocoon folder PNG!
    const char* key = "folder_mint";
    if (item.folder_id == "smart_favorites") {
        key = "folder_coral";
    } else if (item.folder_id.rfind("smart_", 0) == 0) {
        switch (item.platform) {
            case PlatformKind::PsVita:    key = "folder_breeze"; break;
            case PlatformKind::Homebrew:  key = "folder_mint"; break;
            case PlatformKind::Psp:       key = "folder_wisteria"; break;
            case PlatformKind::Ps1:       key = "folder_dawn"; break;
            case PlatformKind::Gba:       key = "folder_orchid"; break;
            case PlatformKind::Snes:      key = "folder_orchid"; break;
            case PlatformKind::Nes:       key = "folder_coral"; break;
            case PlatformKind::N64:       key = "folder_sunflower"; break;
            case PlatformKind::Nds:       key = "folder_breeze"; break;
            case PlatformKind::N3ds:      key = "folder_coral"; break;
            case PlatformKind::GbGbc:     key = "folder_mint"; break;
            case PlatformKind::Genesis:   key = "folder_stormy"; break;
            case PlatformKind::Dreamcast: key = "folder_cloud"; break;
            case PlatformKind::Pico8:     key = "folder_sunflower"; break;
            default:                      key = "folder_slate"; break;
        }
    } else {
        // Custom folder: deterministic vibrant palette from folder id hash
        static constexpr const char* kCycle[9] = {
            "folder_mint", "folder_breeze", "folder_coral", "folder_orchid",
            "folder_dawn", "folder_sunflower", "folder_wisteria", "folder_stormy", "folder_cloud"
        };
        size_t h = std::hash<std::string>{}(item.folder_id);
        key = kCycle[h % 9];
    }
    return get_ui_texture(key);
}

void LauncherApp::render_animated_splash_overlay(float t_sec, float progress,
                                                 const std::string& status_msg, float reveal_alpha) {
    // 100% Faithful Animated Cocoon Boot & Loading Screen inspired by startup_splash_intro & startup_splash_breathe!
    const float a = std::clamp(reveal_alpha, 0.0f, 1.0f);
    if (a <= 0.005f) return;

    const float W = static_cast<float>(config::kScreenWidth);
    const float H = static_cast<float>(config::kScreenHeight);
    const Rect full{0, 0, W, H};
    const float out_slide = (1.0f - a) * 110.0f;

    // 1. Fresh Cocoon mint dotted wave backdrop (from real bg2.png + soft top/bottom gradient)
    TextureId mint_wp = get_ui_texture("wallpaper_mint");
    if (mint_wp != kInvalidTexture) {
        renderer_.draw_textured_rect(full, mint_wp, Color{1.0f, 1.0f, 1.0f, a});
        renderer_.draw_gradient_rect(full, Color::from_hex(0x28D89E, 0.32f * a),
                                     Color::from_hex(0x169C72, 0.42f * a));
    } else {
        renderer_.draw_gradient_rect(full, Color::from_hex(0x2AD69C, a), Color::from_hex(0x149B72, a));
    }

    renderer_.draw_textured_rect(full, get_ui_texture("iisu_detail_light"), {1,1,1,.20f * a});

    // 2. Seamless undulating mint-teal layered wave ribbons at top & bottom (matching startup_splash_breathe!)
    // Using contiguous non-overlapping columns guarantees zero alpha seam artifacts while running at 60fps!
    const Color rib_outer = Color::from_hex(0xA6F3D7, 0.50f * a);
    const Color rib_mid   = Color::from_hex(0x6BE6BC, 0.62f * a);
    const Color rib_edge  = Color::from_hex(0x16AA7C, 0.78f * a);
    constexpr int kWaveCols = 64;
    const float col_w = W / static_cast<float>(kWaveCols);
    for (int i = 0; i < kWaveCols; ++i) {
        float x = static_cast<float>(i) * col_w;
        float u = (static_cast<float>(i) + 0.5f) / static_cast<float>(kWaveCols);
        float w1 = std::sin(u * 6.28318f * 1.15f + t_sec * 2.4f) * 14.0f;
        float w2 = std::sin(u * 6.28318f * 1.35f - t_sec * 1.9f) * 11.0f;

        // Top layered wave heights (part smoothly upward during curtain reveal)
        float th_outer = std::max(0.0f, 76.0f + w1 - out_slide);
        float th_mid   = std::max(0.0f, 54.0f + w2 - out_slide);
        float th_edge  = std::max(0.0f, 30.0f + w1 * 0.65f - out_slide);
        if (th_outer > th_mid) renderer_.draw_rect({x, th_mid, col_w + 0.5f, th_outer - th_mid}, rib_outer);
        if (th_mid > th_edge)  renderer_.draw_rect({x, th_edge, col_w + 0.5f, th_mid - th_edge}, rib_mid);
        if (th_edge > 0.0f)    renderer_.draw_rect({x, 0.0f, col_w + 0.5f, th_edge}, rib_edge);

        // Bottom layered wave heights (part smoothly downward during curtain reveal)
        float bh_outer = std::max(0.0f, 78.0f - w2 - out_slide);
        float bh_mid   = std::max(0.0f, 56.0f - w1 - out_slide);
        float bh_edge  = std::max(0.0f, 32.0f - w2 * 0.65f - out_slide);
        if (bh_outer > bh_mid) renderer_.draw_rect({x, H - bh_outer, col_w + 0.5f, bh_outer - bh_mid}, rib_outer);
        if (bh_mid > bh_edge)  renderer_.draw_rect({x, H - bh_mid, col_w + 0.5f, bh_mid - bh_edge}, rib_mid);
        if (bh_edge > 0.0f)    renderer_.draw_rect({x, H - bh_edge, col_w + 0.5f, bh_edge}, rib_edge);
    }

    // 3. Elastic breathing scale & float for the center Cocoon Shell logo
    float breathe = 1.0f + std::sin(t_sec * 3.8f) * 0.028f;
    float pop_in = std::min(1.0f, t_sec / 0.35f);
    float elastic = 1.0f - (1.0f - pop_in) * (1.0f - pop_in) * (1.0f - pop_in);
    float logo_scale = (0.86f + 0.14f * elastic) * breathe * (1.0f + (1.0f - a) * 0.09f);
    float lift_y = (1.0f - a) * -22.0f;

    // 4. Real Cocoon Logo centered with elastic pop & subtle float
    TextureId logo = get_ui_texture("cocoon_logo");
    if (logo != kInvalidTexture) {
        float lw = 310.0f * logo_scale;
        float lh = 138.0f * logo_scale;
        Rect lr{(W - lw) * 0.5f, 134.0f + (138.0f - lh) * 0.5f + lift_y, lw, lh};
        renderer_.draw_textured_rect(lr, logo, Color{1.0f, 1.0f, 1.0f, a});
    } else {
        renderer_.draw_text(W * 0.5f, 188.0f + lift_y, config::kDisplayName,
                            40.0f, Color{1, 1, 1, a}, TextAlign::Center, true);
    }

    // 5. Real 5-frame animated Grub walking caterpillar + smooth frosted status capsule + progress bar!
    int gframe = static_cast<int>(t_sec * 9.5f) % 5;
    TextureId gtex = get_ui_texture("grubwalk_" + std::to_string(gframe));
    float grub_hop = std::abs(std::sin(t_sec * 7.5f)) * 5.0f;
    float prog = std::clamp(progress, 0.0f, 1.0f);

    float pill_w = std::clamp(renderer_.measure_text(status_msg, 14.5f, true) + 92.0f, 330.0f, 560.0f);
    Rect pill{(W - pill_w) * 0.5f, 312.0f + lift_y * 0.5f, pill_w, 58.0f};
    renderer_.draw_rect({pill.x - 1.0f, pill.y + 4.0f, pill.w + 2.0f, pill.h + 2.0f},
                        Color{0.04f, 0.25f, 0.18f, 0.18f * a}, 22.0f);
    renderer_.draw_rect(pill, Color{1.0f, 1.0f, 1.0f, 0.94f * a}, 22.0f);

    // Animated Grub on left of pill
    if (gtex != kInvalidTexture) {
        renderer_.draw_rect({pill.x + 17.0f, pill.y + 43.0f, 30.0f, 6.0f},
                            Color::from_hex(0x1EA97B, 0.20f * a), 3.0f);
        renderer_.draw_textured_rect({pill.x + 10.0f, pill.y + 6.0f - grub_hop, 44.0f, 44.0f},
                                     gtex, Color{1.0f, 1.0f, 1.0f, a});
    } else {
        renderer_.draw_textured_rect({pill.x + 16.0f, pill.y + 14.0f - grub_hop, 28.0f, 28.0f},
                                     get_icon("grub"), Color::from_hex(0x20BA88, a));
    }

    renderer_.draw_text(pill.x + 64.0f, pill.y + 12.0f, status_msg,
                        14.2f, Color::from_hex(0x1E293B, a), TextAlign::Left, true);

    // Smooth capsule loading bar inside pill
    Rect track{pill.x + 64.0f, pill.y + 38.0f, pill.w - 86.0f, 8.0f};
    renderer_.draw_rect(track, Color::from_hex(0xDCEAE4, a), 4.0f);
    float fill_w = std::max(14.0f, track.w * prog);
    renderer_.draw_gradient_rect({track.x, track.y, fill_w, track.h},
                                 Color::from_hex(0x2EE3A6, a), Color::from_hex(0x16B484, a), 4.0f);
    // Subtle gliding specular pulse along the loading bar
    float shimmer_x = track.x + std::fmod(t_sec * 180.0f, std::max(24.0f, fill_w));
    float shimmer_w = std::min(32.0f, track.x + fill_w - shimmer_x);
    if (shimmer_w > 6.0f) {
        renderer_.draw_rect({shimmer_x, track.y + 1.0f, shimmer_w, track.h - 2.0f},
                            Color{1.0f, 1.0f, 1.0f, 0.42f * a}, 3.0f);
    }

    // Subtle version footer pill
    renderer_.draw_text(W * 0.5f, 496.0f + out_slide * 0.5f,
                        std::string(config::kDisplayName) + " for PS Vita  |  v" + config::kVersion,
                        12.5f, Color{1.0f, 1.0f, 1.0f, 0.90f * a}, TextAlign::Center, true);
}

void LauncherApp::render_splash_frame(const std::string& status_msg, float progress, float anim_t) {
    // Show animated Cocoon Mint Splash immediately during boot stages so PS Vita NEVER sits on a black screen!
    if (!startup_opts_.screenshot_path.empty() && !startup_opts_.force_splash_screen) return;
    renderer_.begin_frame(Color::from_hex(0x22C993));
    in_frame_ = true;
    render_animated_splash_overlay(anim_t, progress, status_msg, 1.0f);
    in_frame_ = false;
    renderer_.end_frame();
}

void LauncherApp::apply_single_scraped_meta(const ScrapedMetadata& m) {
    auto invalidate_path = [&](const std::string& p) {
        if (p.empty()) return;
        failed_tex_paths_.erase(p);
        pending_tex_set_.erase(p);
        auto it = art_cache_.find(p);
        if (it != art_cache_.end()) {
            if (it->second.tex != kInvalidTexture) {
                renderer_.destroy_texture(it->second.tex);
            }
            art_cache_.erase(it);
        }
    };

    invalidate_path(m.cover_path);
    invalidate_path(m.hero_path);
    invalidate_path(m.logo_path);
    invalidate_path(m.screenshot_path);

    auto apply_to = [&](GameItem& g) {
        if (!m.cover_path.empty()) g.cover_path = m.cover_path;
        if (!m.hero_path.empty()) g.hero_path = m.hero_path;
        if (!m.logo_path.empty()) g.logo_path = m.logo_path;
        if (!m.screenshot_path.empty()) g.screenshot_path = m.screenshot_path;
        if (!m.summary.empty()) g.description = m.summary;
        if (!m.release_year.empty()) g.release_year = m.release_year;
        if (!m.developer.empty()) g.developer = m.developer;
        if (!m.publisher.empty()) g.publisher = m.publisher;
        if (!m.source.empty()) g.scrape_source = m.source;
    };
    if (auto* g = library_.find_game_mut(m.game_id)) apply_to(*g);
    for (auto& hi : library_.home_items) {
        if (!hi.is_folder && hi.id == m.game_id) apply_to(hi);
    }
    for (auto& ai : active_items_) {
        if (!ai.is_folder && ai.id == m.game_id) apply_to(ai);
    }
    scraped_meta_[m.game_id] = m;
    if (cur_hero_item_id_ == m.game_id) {
        prev_hero_path_.clear();
        hero_fade_ = 0.0f;
    }
    blur_dirty_ = true;
}

void LauncherApp::apply_scraped_metadata_to_library() {
    scraped_meta_ = load_scraped_meta(platform_.data_root());
    for (const auto& [id, m] : scraped_meta_) {
        apply_single_scraped_meta(m);
    }
}

void LauncherApp::start_scrape_single(const GameItem& item) {
    if (item.is_folder) return;
    std::vector<ScrapeJobItem> jobs;
    jobs.push_back({item.id, item.title, item.platform, item.cover_path, item.hero_path});
    auto mode = static_cast<ScrapeSourceMode>(std::clamp(settings_.scrape_source_mode, 0, 2));
    scrape_worker_.start_batch(platform_.data_root(), std::move(jobs), mode,
                               /*overwrite_existing=*/true,
                               /*sync_launchbox_first=*/false);
    overlay_ = AppOverlay::Scrape;
    scrape_cue_pending_ = true;
    platform_.play_sfx("grub_hi");
}

void LauncherApp::start_scrape_all_missing(bool overwrite_all) {
    std::vector<ScrapeJobItem> jobs;
    jobs.reserve(library_.games.size());
    for (const auto& g : library_.games) {
        if (g.is_folder) continue;
        bool has_scraped_banner = (!g.scrape_source.empty() && !g.hero_path.empty() &&
                                   g.hero_path.find("/placeholders/") == std::string::npos);
        if (overwrite_all || !has_scraped_banner) {
            jobs.push_back({g.id, g.title, g.platform, g.cover_path, g.hero_path});
        }
    }
    if (jobs.empty()) {
        toast_msg_ = "All titles already have scraped artwork & banners!";
        toast_timer_ = 2.4f;
        return;
    }
    auto mode = static_cast<ScrapeSourceMode>(std::clamp(settings_.scrape_source_mode, 0, 2));
    scrape_worker_.start_batch(platform_.data_root(), std::move(jobs), mode,
                               overwrite_all,
                               /*sync_launchbox_first=*/(mode == ScrapeSourceMode::LaunchBoxOnly && !launchbox_db_ready_));
    overlay_ = AppOverlay::Scrape;
    scrape_cue_pending_ = true;
    platform_.play_sfx("grub_hi");
}

void LauncherApp::start_launchbox_db_sync() {
    scrape_worker_.start_launchbox_sync_only(platform_.data_root());
    overlay_ = AppOverlay::Scrape;
    platform_.play_sfx("saving");
}

void LauncherApp::load_or_scan_library(bool force_rescan) {
    bool loaded_from_cache = false;
    if (!settings_.mock_mode && !force_rescan) {
        loaded_from_cache = load_library_cache(platform_.data_root(), platform_.asset_root(), library_);
    }

    if (!loaded_from_cache) {
        if (!settings_.mock_mode) {
            render_splash_frame("Scanning PS Vita apps, Adrenaline & ROMs...");
        }
        library_ = scan_library(platform_.asset_root(), platform_.data_root(), settings_.mock_mode);
        if (!library_.using_mock_data) {
            save_library_cache(platform_.data_root(), library_);
        }
    }

    apply_player_overrides(library_, player_overrides_);
    merge_custom_folders_into_library();
    apply_user_meta_to_library(library_, user_meta_);
    apply_scraped_metadata_to_library();
}

void LauncherApp::ensure_picnic_shots_loaded() {
    if (picnic_shots_loaded_) return;
    picnic_shots_loaded_ = true;
    picnic_shots_.clear();
#ifdef __vita__
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (fs::exists("ux0:picture/SCREENSHOT", ec)) {
            for (const auto& entry : fs::recursive_directory_iterator("ux0:picture/SCREENSHOT", ec)) {
                if (!entry.is_regular_file(ec)) continue;
                auto ext = entry.path().extension().string();
                if (ext == ".png" || ext == ".PNG" || ext == ".jpg" || ext == ".JPG") {
                    picnic_shots_.emplace_back(entry.path().stem().string(), entry.path().string());
                    if (picnic_shots_.size() >= 24) break;
                }
            }
        }
    }
#endif
    if (picnic_shots_.empty()) {
        for (size_t i = 0; i < std::min<size_t>(6, library_.games.size()); ++i) {
            picnic_shots_.emplace_back(library_.games[i].title, library_.games[i].hero_path);
        }
    }
}

void LauncherApp::preload_initial_art() {
    // Warm up the selected hero + first page of tiles off-scene so Frame 1 is immediately rich
    if (const auto* sel = selected_item()) {
        if (!sel->hero_path.empty()) load_texture_offscreen(sel->hero_path);
        if (!sel->logo_path.empty()) load_texture_offscreen(sel->logo_path);
        if (!sel->is_folder && !sel->cover_path.empty()) load_texture_offscreen(sel->cover_path);
    }
    int limit = std::min<int>(12, static_cast<int>(active_items_.size()));
    for (int i = 0; i < limit; ++i) {
        const auto& it = active_items_[static_cast<size_t>(i)];
        if (!it.is_folder && !it.cover_path.empty()) {
            load_texture_offscreen(it.cover_path);
        }
    }
}

bool LauncherApp::init(const StartupOptions& opts) {
    startup_opts_ = opts;
    settings_.mock_mode = config::kDefaultMockMode || opts.force_mock_mode || !platform_.is_vita_hardware_build();

    preload_core_assets();
    render_splash_frame("Waking up Cocoon...", 0.22f, 0.12f);

    load_settings_and_state(platform_.data_root(), settings_, session_);

    if (opts.force_mock_mode) settings_.mock_mode = true;
    if (opts.force_grid_rows >= 1 && opts.force_grid_rows <= 5) settings_.grid_rows = opts.force_grid_rows;
    if (opts.force_one_row_style >= 0 && opts.force_one_row_style <= 3) {
        settings_.one_row_style = static_cast<OneRowStyle>(opts.force_one_row_style);
    }
    if (opts.force_surface == 0) settings_.surface_material = SurfaceMaterial::Glass;
    else if (opts.force_surface == 1) settings_.surface_material = SurfaceMaterial::Solid;
    if (opts.force_theme >= 0 && opts.force_theme <= 2) {
        settings_.theme_mode = static_cast<ThemeMode>(opts.force_theme);
    }
    if (opts.start_in_blur_poc) {
        overlay_ = AppOverlay::BlurPoc;
    } else if (opts.force_overlay >= 0 && opts.force_overlay <= static_cast<int>(AppOverlay::Widgets)) {
        overlay_ = static_cast<AppOverlay>(opts.force_overlay);
        if (overlay_ == AppOverlay::GameInfo) {
            if (opts.force_info_tab >= 0) {
                game_info_tabs_open_ = true;
                game_info_tab_ = std::clamp(opts.force_info_tab, 0, 3);
            } else {
                game_info_tabs_open_ = false;
                game_info_tab_ = 0;
            }
        }
    }

    platform_.set_sound_enabled(settings_.sound_enabled);
    if (startup_opts_.screenshot_path.empty()) {
        platform_.play_sfx("load");
    }
    return_plugin_status_ = platform_.detect_return_plugin();
    installed_runners_ = platform_.installed_runners_summary();
    runner_statuses_ = platform_.query_installed_runners();

    render_splash_frame("Loading themes & metadata...", 0.50f, 0.36f);

    {
        std::ifstream lb_check(platform_.data_root() + "/launchbox_index.tsv");
        launchbox_db_ready_ = lb_check.good();
    }

    custom_themes_ = scan_custom_themes(platform_.data_root());
    presets_ = load_home_presets(platform_.data_root());
    player_overrides_ = load_player_overrides(platform_.data_root());
    custom_folders_ = load_custom_folders(platform_.data_root());
    rom_scan_cfg_ = load_rom_scan_config(platform_.data_root());
    user_meta_ = load_user_meta(platform_.data_root());

    render_splash_frame("Preparing your library...", 0.78f, 0.60f);
    load_or_scan_library(/*force_rescan=*/false);

    // Ingest VitaAutoLauncher played.txt sessions if VAL is the sole active return plugin
    std::vector<std::pair<std::string, int>> played;
    if (platform_.consume_playtime_logs(played)) {
        bool meta_changed = false;
        for (const auto& [tid, secs] : played) {
            if (auto* g = library_.find_game_mut(tid)) {
                g->playtime_seconds += secs;
                user_meta_.playtime_seconds[g->id] = g->playtime_seconds;
                meta_changed = true;
            }
        }
        if (meta_changed) save_user_meta(platform_.data_root(), user_meta_);
    }

    rebuild_active_list();
    restore_selection_from_state();
    if (overlay_ == AppOverlay::AppDrawer) open_shelf(Shelf::Apps);
    if (overlay_ == AppOverlay::Widgets) ensure_picnic_shots_loaded();

    if (!session_.last_launched_title.empty()) {
        toast_msg_ = "Restored position after: " + session_.last_launched_title;
        toast_timer_ = 3.5f;
        session_.last_launched_title.clear();
    }
    if (overlay_ == AppOverlay::GameInfo) {
        for (size_t i = 0; i < active_items_.size(); ++i) {
            if (!active_items_[i].is_folder) {
                session_.selected_index = static_cast<int>(i);
                break;
            }
        }
        refresh_selected_trophies();
    } else if (overlay_ == AppOverlay::PicnicPod) {
        ensure_picnic_shots_loaded();
    } else if (overlay_ == AppOverlay::SilkPod) {
        if (startup_opts_.screenshot_path.empty()) {
            silk_worker_.fetch_catalog_async(platform_.data_root(), false);
        }
    } else if (overlay_ == AppOverlay::PlayerPicker) {
        int chosen = -1;
        for (size_t i = 0; i < active_items_.size(); ++i) {
            if (!active_items_[i].is_folder &&
                (active_items_[i].platform == PlatformKind::Ps1 || active_items_[i].platform == PlatformKind::Psp)) {
                chosen = static_cast<int>(i);
                break;
            }
        }
        if (chosen < 0) {
            for (size_t i = 0; i < active_items_.size(); ++i) {
                if (!active_items_[i].is_folder &&
                    available_players_for_platform(active_items_[i].platform).size() > 1) {
                    chosen = static_cast<int>(i);
                    break;
                }
            }
        }
        if (chosen < 0) {
            for (size_t i = 0; i < active_items_.size(); ++i) {
                if (!active_items_[i].is_folder) {
                    chosen = static_cast<int>(i);
                    break;
                }
            }
        }
        if (chosen >= 0) session_.selected_index = chosen;
    }

    folder_zoom_.reset(1.0f);
    folder_alpha_ = 1.0f;
    for (auto& s : tile_scales_) s.reset(1.0f);
    for (auto& d : dock_scales_) d.reset(1.0f);
    silk_tab_slide_.reset(static_cast<float>(silk_tab_));
    info_tab_slide_.reset(static_cast<float>(game_info_tab_));
    prev_overlay_ = overlay_;
    overlay_anim_ = 1.0f;

    img_loader_.start();
    if (!startup_opts_.screenshot_path.empty()) {
        preload_initial_art();
        if (startup_opts_.force_splash_screen) {
            boot_splash_active_ = true;
            boot_splash_timer_ = 0.42f;
            boot_splash_status_ = "Preparing your library (" + std::to_string(library_.games.size()) + " titles)...";
        }
    } else {
        // Queue first page asynchronously on background worker so startup is instantaneous!
        if (const auto* sel = selected_item()) {
            if (!sel->hero_path.empty()) img_loader_.request(sel->hero_path);
            if (!sel->logo_path.empty()) img_loader_.request(sel->logo_path);
            if (!sel->is_folder && !sel->cover_path.empty()) img_loader_.request(sel->cover_path);
        }
        int limit = std::min<int>(12, static_cast<int>(active_items_.size()));
        for (int i = 0; i < limit; ++i) {
            const auto& it = active_items_[static_cast<size_t>(i)];
            if (!it.is_folder && !it.cover_path.empty()) img_loader_.request(it.cover_path);
        }
        // Launch into silky 60fps animated Cocoon loading-to-home curtain reveal!
        boot_splash_active_ = true;
        boot_splash_timer_ = 0.0f;
        boot_splash_status_ = "Ready! " + std::to_string(library_.games.size()) + " titles loaded";
        home_enter_anim_ = 0.0f;
    }
    blur_dirty_ = true;
    return true;
}

void LauncherApp::shutdown() {
    scrape_worker_.stop_and_join();
    silk_worker_.stop_and_join();
    img_loader_.stop();
    http_global_shutdown();
    persist_state();
    for (auto& [name, tid] : ui_cache_) {
        if (tid != kInvalidTexture) renderer_.destroy_texture(tid);
    }
    ui_cache_.clear();
    for (auto& [path, tid] : icon_cache_) {
        if (tid != kInvalidTexture) renderer_.destroy_texture(tid);
    }
    icon_cache_.clear();
    for (auto& [path, entry] : art_cache_) {
        if (entry.tex != kInvalidTexture) renderer_.destroy_texture(entry.tex);
    }
    art_cache_.clear();
    pending_tex_loads_.clear();
    pending_tex_set_.clear();
    failed_tex_paths_.clear();
}

const std::vector<GameItem>& LauncherApp::current_items() const { return active_items_; }
std::vector<GameItem>& LauncherApp::current_items_mut() { return active_items_; }

const GameItem* LauncherApp::selected_item() const {
    // Detail opened from a filtered shelf need not be on the current Home page.
    if (overlay_ == AppOverlay::GameInfo && detail_index_ >= 0 &&
        detail_index_ < static_cast<int>(library_.games.size())) return &library_.games[detail_index_];
    if (active_items_.empty()) return nullptr;
    int idx = std::clamp(session_.selected_index, 0, static_cast<int>(active_items_.size()) - 1);
    const auto& top = active_items_[static_cast<size_t>(idx)];
    if (settings_.grid_rows == 1 && settings_.one_row_style == OneRowStyle::Docket &&
        session_.docket_expanded && top.is_folder) {
        auto sub = library_.items_in_folder(top.folder_id);
        if (!sub.empty()) {
            int sidx = std::clamp(session_.docket_sub_index, 0, static_cast<int>(sub.size()) - 1);
            return sub[static_cast<size_t>(sidx)];
        }
    }
    return &top;
}

TextureId LauncherApp::get_ui_texture(const std::string& name) {
    auto it = ui_cache_.find(name);
    if (it != ui_cache_.end()) return it->second;
    return kInvalidTexture;
}

void LauncherApp::evict_art_cache_if_needed() {
    // Bounded LRU eviction strictly OUTSIDE begin_frame/end_frame to keep Vita GXM 100% stable!
    const size_t max_entries = platform_.is_vita_hardware_build() ? 56u : 192u;
    if (art_cache_.size() < max_entries) return;
    auto oldest = art_cache_.end();
    for (auto cur = art_cache_.begin(); cur != art_cache_.end(); ++cur) {
        if (cur->second.last_used_frame >= frame_count_) continue;
        if (oldest == art_cache_.end() || cur->second.last_used_frame < oldest->second.last_used_frame) {
            oldest = cur;
        }
    }
    if (oldest != art_cache_.end()) {
        if (oldest->second.tex != kInvalidTexture) renderer_.destroy_texture(oldest->second.tex);
        art_cache_.erase(oldest);
    }
}

TextureId LauncherApp::load_texture_offscreen(const std::string& path) {
    if (path.empty()) return kInvalidTexture;
    auto it = art_cache_.find(path);
    if (it != art_cache_.end()) {
        it->second.last_used_frame = frame_count_;
        return it->second.tex;
    }
    if (failed_tex_paths_.count(path) > 0) return kInvalidTexture;

    evict_art_cache_if_needed();

    TextureId tid = renderer_.load_texture_png(path);
    if (tid == kInvalidTexture) {
        failed_tex_paths_.insert(path);
        return kInvalidTexture;
    }
    art_cache_[path] = ArtCacheEntry{tid, frame_count_, -10.0f};
    return tid;
}

void LauncherApp::process_pending_textures(int max_per_frame) {
    std::string cur_hero;
    if (const auto* sel = selected_item()) cur_hero = sel->hero_path;

    // 1. Interactive mode: upload already-decoded RGBA images from background AsyncImageLoader (<0.4ms/tex!)
    int uploaded = 0;
    DecodedImageResult res;
    while (uploaded < max_per_frame && img_loader_.pop_ready(res)) {
        if (art_cache_.count(res.path) > 0) continue;
        if (!res.ok || res.image.width <= 0 || res.image.height <= 0) {
            failed_tex_paths_.insert(res.path);
            continue;
        }
        evict_art_cache_if_needed();
        TextureId tid = renderer_.create_texture_rgba(res.image.width, res.image.height, res.image.pixels.data());
        if (tid == kInvalidTexture) {
            failed_tex_paths_.insert(res.path);
            continue;
        }
        art_cache_[res.path] = ArtCacheEntry{tid, frame_count_, anim_time_};
        if (res.path == cur_hero) blur_dirty_ = true;
        ++uploaded;
    }

    // 2. Synchronous fallback ONLY for headless --screenshot batch capture mode
    if (!startup_opts_.screenshot_path.empty() && !pending_tex_loads_.empty()) {
        int loaded = 0;
        size_t consumed = 0;
        while (consumed < pending_tex_loads_.size() && loaded < max_per_frame) {
            std::string path = pending_tex_loads_[consumed++];
            pending_tex_set_.erase(path);
            if (art_cache_.count(path) > 0 || failed_tex_paths_.count(path) > 0) continue;
            TextureId tid = load_texture_offscreen(path);
            if (tid != kInvalidTexture && path == cur_hero) blur_dirty_ = true;
            ++loaded;
        }
        if (consumed > 0) {
            pending_tex_loads_.erase(pending_tex_loads_.begin(),
                                     pending_tex_loads_.begin() + static_cast<std::ptrdiff_t>(consumed));
        }
    }
}

TextureId LauncherApp::get_texture(const std::string& path, float* out_fade_alpha) {
    if (out_fade_alpha) *out_fade_alpha = 1.0f;
    if (path.empty()) return kInvalidTexture;
    auto it = art_cache_.find(path);
    if (it != art_cache_.end()) {
        it->second.last_used_frame = frame_count_;
        if (out_fade_alpha) {
            float age = anim_time_ - it->second.loaded_time;
            float t = std::clamp(age / 0.18f, 0.0f, 1.0f);
            *out_fade_alpha = t * (2.0f - t);  // smooth ease-out fade-in!
        }
        return it->second.tex;
    }
    if (failed_tex_paths_.count(path) > 0) return kInvalidTexture;

    if (in_frame_) {
        // NEVER decode or allocate GXM textures mid-scene! Hand off to background decoder thread.
        if (startup_opts_.screenshot_path.empty()) {
            img_loader_.request(path);
        } else if (pending_tex_set_.count(path) == 0 && pending_tex_loads_.size() < 48) {
            pending_tex_set_.insert(path);
            pending_tex_loads_.push_back(path);
        }
        return kInvalidTexture;
    }
    return load_texture_offscreen(path);
}

TextureId LauncherApp::get_icon(const std::string& name) {
    auto it = icon_cache_.find(name);
    if (it != icon_cache_.end()) return it->second;
    if (in_frame_) return kInvalidTexture;
    TextureId tid = renderer_.load_texture_png(platform_.asset_root() + "/icons/" + name + ".png");
    icon_cache_[name] = tid;
    return tid;
}

void LauncherApp::update_animations(float dt_sec) {
    frame_dt_ = std::clamp(dt_sec, 0.001f, 0.05f);

    // 0. Animated Cocoon Boot Loading Curtain -> Staggered Home Reveal!
    if (boot_splash_active_) {
        if (startup_opts_.force_splash_screen && !startup_opts_.screenshot_path.empty()) {
            // Keep animated splash frozen at hero peak for --splash visual verification
            boot_splash_timer_ = 0.42f;
        } else {
            float prev_t = boot_splash_timer_;
            boot_splash_timer_ += frame_dt_;
            if (prev_t < 0.50f && boot_splash_timer_ >= 0.50f) {
                platform_.play_sfx("source_loading_complete");
            }
            if (boot_splash_timer_ >= 0.52f) {
                home_enter_anim_ = std::min(1.0f, home_enter_anim_ + frame_dt_ / 0.42f);
            }
            if (boot_splash_timer_ >= 0.98f) {
                if (overlay_ == AppOverlay::None) platform_.play_sfx("item_animate_in");
                boot_splash_active_ = false;
            }
        }
    } else if (home_enter_anim_ < 1.0f) {
        home_enter_anim_ = std::min(1.0f, home_enter_anim_ + frame_dt_ / 0.36f);
    }

    // Home becomes interactive immediately on Back. A new overlay interrupts the exit.
    if (overlay_ != prev_overlay_) {
        const bool switching_windows = overlay_ != AppOverlay::None && prev_overlay_ != AppOverlay::None;
        closing_ = overlay_ == AppOverlay::None && prev_overlay_ != AppOverlay::BlurPoc
                 && startup_opts_.screenshot_path.empty() ? prev_overlay_ : AppOverlay::None;
        prev_overlay_ = overlay_;
        if (closing_ == AppOverlay::None) {
            // Keep the new window opaque when replacing another one. This
            // avoids flashing Home between a shelf, details and its parent.
            replacing_window_ = switching_windows;
            overlay_anim_ = startup_opts_.screenshot_path.empty() ? (switching_windows ? .45f : 0.f) : 1.f;
            menu_hl_init_ = picnic_slide_init_ = focus_init_ = false;
            info_tab_slide_.reset(static_cast<float>(game_info_tab_));
        }
    }
    if (closing_ != AppOverlay::None) {
        overlay_anim_ = std::max(0.f, overlay_anim_ - frame_dt_ / .14f);
        if (overlay_anim_ <= 0.f) closing_ = AppOverlay::None;
    } else {
        overlay_anim_ = std::min(1.f, overlay_anim_ + frame_dt_ / .23f);
    }

    // 2. Detect selected item change -> Hero crossfade + Ken-Burns settle + title slide + juicy tile bounce!
    if (const auto* sel = selected_item()) {
        if (sel->id != cur_hero_item_id_) {
            if (!cur_hero_item_id_.empty()) {
                hero_fade_ = startup_opts_.screenshot_path.empty() ? 0.0f : 1.0f;
                hero_title_slide_ = startup_opts_.screenshot_path.empty() ? 16.0f : 0.0f;
                hero_scale_ = startup_opts_.screenshot_path.empty() ? 1.045f : 1.0f;
            }
            cur_hero_item_id_ = sel->id;
        }
        if (hero_fade_ >= 0.99f) {
            prev_hero_path_ = sel->hero_path;
            prev_hero_is_folder_ = sel->is_folder;
            prev_hero_color_ = sel->accent_color;
            prev_hero_icon_ = (sel->folder_id == "smart_favorites") ? "star"
                            : (sel->folder_id.rfind("smart_", 0) == 0 ? platform_icon_name(sel->platform) : "folder");
        }
    }
    if (hero_fade_ < 1.0f) {
        hero_fade_ = std::min(1.0f, hero_fade_ + frame_dt_ / 0.24f);
        if (hero_fade_ >= 1.0f) {
            if (const auto* sel = selected_item()) {
                prev_hero_path_ = sel->hero_path;
                prev_hero_is_folder_ = sel->is_folder;
                prev_hero_color_ = sel->accent_color;
                prev_hero_icon_ = (sel->folder_id == "smart_favorites") ? "star"
                                : (sel->folder_id.rfind("smart_", 0) == 0 ? platform_icon_name(sel->platform) : "folder");
            }
        }
    }
    hero_title_slide_ = damp(hero_title_slide_, 0.0f, 17.0f, frame_dt_);
    hero_scale_ = damp(hero_scale_, 1.0f, 10.5f, frame_dt_);
    press_bounce_ = damp(press_bounce_, 0.0f, 18.0f, frame_dt_);

    // 3. Grid page slide & folder zoom springs
    const int rows = settings_.grid_rows;
    const int cols = (rows == 2 ? 6 : (rows == 3 ? 8 : (rows == 4 ? 10 : 12)));
    const int per_page = std::max(1, rows * cols);
    const int cur_page = (rows > 1) ? (session_.selected_index / per_page) : 0;
    if (rows > 1 && cur_page != prev_grid_page_) {
        page_slide_x_.reset((cur_page > prev_grid_page_) ? 88.f : -88.f);
        folder_alpha_ = .22f;
        cursor_initialized_ = false;
        prev_grid_page_ = cur_page;
    }
    page_slide_x_.step(0.0f, 440.0f, 39.0f, frame_dt_);
    folder_zoom_.step(1.0f, 400.0f, 30.0f, frame_dt_);
    if (folder_alpha_ < 1.0f) {
        folder_alpha_ = std::min(1.0f, folder_alpha_ + frame_dt_ / 0.19f);
    }

    // 4. Per-tile selection spring kick + smooth scale relaxation
    const int local_sel = (rows > 1) ? (session_.selected_index % per_page) : session_.selected_index;
    if (session_.selected_index != prev_selected_index_) {
        prev_selected_index_ = session_.selected_index;
        if (!focus_on_dock_ && local_sel >= 0 && local_sel < static_cast<int>(tile_scales_.size())) {
            tile_scales_[static_cast<size_t>(local_sel)].kick(1.35f);
        }
    }
    for (size_t i = 0; i < tile_scales_.size(); ++i) {
        bool is_sel = (!focus_on_dock_ && static_cast<int>(i) == local_sel);
        float target = is_sel ? (1.05f - press_bounce_ * 0.06f) : 1.0f;
        tile_scales_[i].step(target, 460.f, 33.f, frame_dt_);
    }

    // 5. Dock Pod icon spring bounce
    for (int i = 0; i < 6; ++i) {
        bool is_sel = (focus_on_dock_ && dock_index_ == i);
        dock_scales_[static_cast<size_t>(i)].step(is_sel ? 1.15f : 1.0f, 490.0f, 34.0f, frame_dt_);
    }

    // 6. Smooth Tab Pill & Picnic Polaroid Carousel springs!
    if (!startup_opts_.screenshot_path.empty()) {
        silk_tab_slide_.reset(static_cast<float>(silk_tab_));
        info_tab_slide_.reset(static_cast<float>(game_info_tab_));
        picnic_slide_.reset(static_cast<float>(picnic_cursor_));
        picnic_slide_init_ = true;
    } else {
        silk_tab_slide_.step(static_cast<float>(silk_tab_), 460.0f, 32.0f, frame_dt_);
        info_tab_slide_.step(static_cast<float>(game_info_tab_), 460.0f, 32.0f, frame_dt_);
        if (!picnic_slide_init_) {
            picnic_slide_.reset(static_cast<float>(picnic_cursor_));
            picnic_slide_init_ = true;
        } else {
            picnic_slide_.step(static_cast<float>(picnic_cursor_), 360.0f, 28.0f, frame_dt_);
        }
    }
}

float LauncherApp::smooth_menu_highlight(float target_y) {
    if (!menu_hl_init_ || !startup_opts_.screenshot_path.empty()) {
        menu_hl_y_.reset(target_y);
        menu_hl_init_ = true;
    } else {
        menu_hl_y_.step(target_y, 520.0f, 34.0f, frame_dt_);
    }
    return menu_hl_y_.value;
}

void LauncherApp::rebuild_active_list() {
    cached_search_platform_ = -2;
    search_results_.clear();
    search_hits_.clear();
    update_widget_stats();
    active_items_.clear();
    if (session_.active_folder_id.empty()) {
        active_items_ = library_.home_items;
    } else {
        auto ptrs = library_.items_in_folder(session_.active_folder_id);
        for (const auto* g : ptrs) active_items_.push_back(*g);
        if (active_items_.empty()) {
            session_.active_folder_id.clear();
            active_items_ = library_.home_items;
        }
    }
    sort_game_items(active_items_, sort_mode_);
    if (!active_items_.empty()) {
        session_.selected_index = std::clamp(session_.selected_index, 0,
                                             static_cast<int>(active_items_.size()) - 1);
    } else {
        session_.selected_index = 0;
    }
    cursor_initialized_ = false;
    prev_selected_index_ = -1;
    for (auto& s : tile_scales_) s.reset(1.0f);
    img_loader_.clear_pending();
    blur_dirty_ = true;
}

void LauncherApp::restore_selection_from_state() {
    if (active_items_.empty()) return;
    if (!session_.selected_item_id.empty()) {
        for (size_t i = 0; i < active_items_.size(); ++i) {
            if (active_items_[i].id == session_.selected_item_id) {
                session_.selected_index = static_cast<int>(i);
                scroll_offset_ = static_cast<float>(session_.selected_index);
                return;
            }
        }
    }
    session_.selected_index = std::clamp(session_.selected_index, 0,
                                         static_cast<int>(active_items_.size()) - 1);
    scroll_offset_ = static_cast<float>(session_.selected_index);
}

void LauncherApp::sync_state_from_selection() {
    if (!active_items_.empty()) {
        int idx = std::clamp(session_.selected_index, 0, static_cast<int>(active_items_.size()) - 1);
        session_.selected_index = idx;
        session_.selected_item_id = active_items_[static_cast<size_t>(idx)].id;
    }
}

void LauncherApp::persist_state() {
    sync_state_from_selection();
    save_settings_and_state(platform_.data_root(), settings_, session_);
}

void LauncherApp::export_rtl_theme_if_active() {
    if (return_plugin_status_ != ReturnPluginStatus::ReturnToLauncher) {
        toast_msg_ = "RTL Theme export requires Return-to-Launcher as sole plugin";
        toast_timer_ = 2.5f;
        return;
    }
    ThemePalette pal = active_palette();
    std::string ini = build_rtl_theme_ini(config::kDisplayName, 1, pal.bg_top, pal.accent_start, pal.text_primary);
    std::string dir = std::string("ux0:data/ReturnToLauncher/themes/") + config::kTitleId;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::ofstream ofs(dir + "/theme.ini", std::ios::binary | std::ios::trunc);
    if (ofs) {
        ofs.write(ini.data(), static_cast<std::streamsize>(ini.size()));
        toast_msg_ = "Exported PS menu theme for Return-to-Launcher";
    } else {
        toast_msg_ = "Could not write ux0:data/ReturnToLauncher/themes/";
    }
    toast_timer_ = 2.5f;
}

bool LauncherApp::tick_and_render(float dt_sec) {
    anim_time_ += dt_sec;
    if (toast_timer_ > 0.0f) toast_timer_ = std::max(0.0f, toast_timer_ - dt_sec);

    // Apply any newly scraped IGDB/LaunchBox artwork & metadata live on UI thread!
    auto done_scrapes = scrape_worker_.drain_completed();
    if (!done_scrapes.empty()) {
        for (const auto& sm : done_scrapes) {
            apply_single_scraped_meta(sm);
            if (!sm.cover_path.empty()) img_loader_.request(sm.cover_path);
            if (!sm.hero_path.empty()) img_loader_.request(sm.hero_path);
            if (!sm.logo_path.empty()) img_loader_.request(sm.logo_path);
        }
        if (!library_.using_mock_data) {
            save_library_cache(platform_.data_root(), library_);
        }
        platform_.play_sfx("window_item_pop");
    }
    if (scrape_cue_pending_ && !scrape_worker_.is_running()) {
        auto result = scrape_worker_.snapshot();
        if (result.finished) {
            scrape_cue_pending_ = false;
            if (!result.cancelled && result.succeeded_count > 0) platform_.play_sfx("download_complete");
        }
    }
    if (!launchbox_db_ready_ && !scrape_worker_.is_running()) {
        auto snap = scrape_worker_.snapshot();
        if (snap.finished && !snap.cancelled) {
            std::ifstream lb_check(platform_.data_root() + "/launchbox_index.tsv");
            if (lb_check.good()) launchbox_db_ready_ = true;
        }
    }

    // Apply any newly downloaded Silk Pod theme live!
    std::string installed_silk = silk_worker_.consume_installed_theme_id();
    if (!installed_silk.empty()) {
        custom_themes_ = scan_custom_themes(platform_.data_root());
        for (size_t i = 0; i < custom_themes_.size(); ++i) {
            if (custom_themes_[i].id == installed_silk ||
                custom_themes_[i].root_dir.find(installed_silk) != std::string::npos) {
                active_custom_theme_idx_ = static_cast<int>(i);
                const auto& t = custom_themes_[i];
                if (t.theme_mode) settings_.theme_mode = *t.theme_mode;
                break;
            }
        }
        blur_dirty_ = true;
        platform_.play_sfx("silk_download_complete");
        toast_msg_ = "Silk Pod theme installed & applied!";
        toast_timer_ = 2.8f;
    }

    InputState in{};
    platform_.poll_input(in, dt_sec);
    if (in.quit_requested) return false;

    handle_input(in, dt_sec);
    update_animations(dt_sec);
    if (overlay_ != AppOverlay::GameInfo && closing_ != AppOverlay::GameInfo) detail_index_ = -1;

    // Upload already-decoded RGBA images from AsyncImageLoader strictly BEFORE begin_frame()!
    int load_budget = startup_opts_.screenshot_path.empty() ? 2 : 64;
    process_pending_textures(load_budget);

    ThemePalette pal = active_palette();

    // Check if low-res cached blur needs refreshing (only when hero/theme/accent/blur-poc changes!)
    std::string cur_hero;
    if (const auto* sel = selected_item()) cur_hero = sel->hero_path;
    if (overlay_ == AppOverlay::BlurPoc) {
        blur_dirty_ = true;
    } else if (cur_hero != last_blur_hero_path_ ||
               settings_.theme_mode != last_blur_theme_ ||
               settings_.accent_index != last_blur_accent_ ||
               active_custom_theme_idx_ != last_blur_custom_theme_) {
        blur_dirty_ = true;
    }

    renderer_.begin_frame(pal.bg_top);
    in_frame_ = true;

    const bool need_blur = (settings_.surface_material == SurfaceMaterial::Glass) ||
                           (overlay_ == AppOverlay::BlurPoc);
    if (need_blur && renderer_.supports_gpu_blur() && blur_dirty_) {
        if (renderer_.begin_blur_capture()) {
            render_backdrop(pal, /*for_blur_capture=*/true);
            renderer_.end_blur_capture_and_blur(1.35f);
            blur_dirty_ = false;
            last_blur_hero_path_ = cur_hero;
            last_blur_theme_ = settings_.theme_mode;
            last_blur_accent_ = settings_.accent_index;
            last_blur_custom_theme_ = active_custom_theme_idx_;
            ++blur_recompute_count_;
        }
    }

    render_backdrop(pal, /*for_blur_capture=*/false);
    if (overlay_ == AppOverlay::BlurPoc) {
        render_blur_poc(pal);
    } else {
        // Full-screen Pods/Settings/Scrape paint their own authentic Cocoon backdrop so skip redrawing Home underneath!
        const bool is_fullscreen_pod =
            (overlay_ == AppOverlay::SilkPod || overlay_ == AppOverlay::LogPod ||
             overlay_ == AppOverlay::PicnicPod || overlay_ == AppOverlay::Scrape ||
             overlay_ == AppOverlay::Settings || overlay_ == AppOverlay::ScanSettings ||
             overlay_ == AppOverlay::Diagnostics || overlay_ == AppOverlay::AppDrawer ||
             overlay_ == AppOverlay::Search || overlay_ == AppOverlay::Widgets);
        if (!is_fullscreen_pod || overlay_anim_ < 1.f) {
            render_home(pal);
        }
        const AppOverlay shown = closing_ == AppOverlay::None ? overlay_ : closing_;
        if (shown != AppOverlay::None && (!replacing_window_ || closing_ != AppOverlay::None))
            renderer_.opacity(window_ease(overlay_anim_));
        switch (shown) {
            case AppOverlay::Widgets:         render_widgets(pal); break;
            case AppOverlay::GameInfo:        render_game_info_overlay(pal); break;
            case AppOverlay::StartMenu:       render_start_menu(pal); break;
            case AppOverlay::ItemMenu:        render_item_menu(pal); break;
            case AppOverlay::Settings:        render_settings_overlay(pal); break;
            case AppOverlay::AppDrawer:       render_app_drawer(pal); break;
            case AppOverlay::MockRunningGame: render_mock_running(pal); break;
            case AppOverlay::Presets:         render_presets_overlay(pal); break;
            case AppOverlay::LogPod:          render_log_pod(pal); break;
            case AppOverlay::PicnicPod:       render_picnic_pod(pal); break;
            case AppOverlay::QuickSettings:   render_quick_settings(pal); break;
            case AppOverlay::Search:          render_search_overlay(pal); break;
            case AppOverlay::PlayerPicker:    render_player_picker(pal); break;
            case AppOverlay::ScanSettings:    render_scan_settings(pal); break;
            case AppOverlay::Diagnostics:     render_diagnostics(pal); break;
            case AppOverlay::SilkPod:         render_silk_pod(pal); break;
            case AppOverlay::Scrape:          render_scrape_overlay(pal); break;
            default: break;
        }
    }
    renderer_.opacity(1.f);
    render_toast(pal);

    if (boot_splash_active_) {
        float prog = std::clamp(0.76f + boot_splash_timer_ * 0.50f, 0.0f, 1.0f);
        float reveal_a = 1.0f;
        if (boot_splash_timer_ > 0.52f) {
            float rt = std::clamp((boot_splash_timer_ - 0.52f) / 0.44f, 0.0f, 1.0f);
            float ease = rt * rt * (3.0f - 2.0f * rt);
            reveal_a = 1.0f - ease;
        }
        render_animated_splash_overlay(0.72f + boot_splash_timer_, prog, boot_splash_status_, reveal_a);
    }

    ++frame_count_;
    if (!startup_opts_.screenshot_path.empty() && !screenshot_taken_ &&
        frame_count_ >= std::max(2, startup_opts_.screenshot_after_frames)) {
        renderer_.capture_screenshot_png(startup_opts_.screenshot_path);
        screenshot_taken_ = true;
        in_frame_ = false;
        renderer_.end_frame();
        return false;
    }

    in_frame_ = false;
    renderer_.end_frame();
    return true;
}

void LauncherApp::handle_input(const InputState& in, float dt_sec) {
    if (boot_splash_active_ && boot_splash_timer_ < 0.52f) {
        if (in.pressed != 0 || in.touch_released) {
            boot_splash_timer_ = 0.52f;
            platform_.play_sfx("source_loading_complete");
        }
        return;
    }
    if (overlay_ == AppOverlay::MockRunningGame) {
        mock_elapsed_sec_ += dt_sec;
        handle_mock_running_input(in);
        return;
    }
    switch (overlay_) {
        case AppOverlay::Widgets:       handle_widget_input(in); break;
        case AppOverlay::None:          handle_home_input(in); break;
        case AppOverlay::GameInfo:      handle_game_info_input(in); break;
        case AppOverlay::StartMenu:     handle_start_menu_input(in); break;
        case AppOverlay::ItemMenu:      handle_item_menu_input(in); break;
        case AppOverlay::Settings:      handle_settings_input(in); break;
        case AppOverlay::AppDrawer:     handle_app_drawer_input(in); break;
        case AppOverlay::BlurPoc:       handle_blur_poc_input(in); break;
        case AppOverlay::Presets:       handle_presets_input(in); break;
        case AppOverlay::LogPod:        handle_log_pod_input(in); break;
        case AppOverlay::PicnicPod:     handle_picnic_pod_input(in); break;
        case AppOverlay::QuickSettings: handle_quick_settings_input(in); break;
        case AppOverlay::Search:        handle_search_input(in); break;
        case AppOverlay::PlayerPicker:  handle_player_picker_input(in); break;
        case AppOverlay::ScanSettings:  handle_scan_settings_input(in); break;
        case AppOverlay::Diagnostics:   handle_diagnostics_input(in); break;
        case AppOverlay::SilkPod:       handle_silk_pod_input(in); break;
        case AppOverlay::Scrape:        handle_scrape_input(in); break;
        default: break;
    }
}

void LauncherApp::handle_home_input(const InputState& in) {
    const int n = static_cast<int>(active_items_.size());
    const int rows = settings_.grid_rows;
    const int cols = (rows == 1) ? std::max(1, n)
                   : (rows == 2 ? 6 : (rows == 3 ? 8 : (rows == 4 ? 10 : 12)));

    if (has_action(in.pressed, Action::Start)) {
        platform_.play_sfx("start_modal_open");
        menu_cursor_ = 0;
        overlay_ = AppOverlay::StartMenu;
        return;
    }
    if (has_action(in.pressed, Action::Select)) {
        platform_.play_sfx("status_open");
        quick_cursor_ = 0;
        overlay_ = AppOverlay::QuickSettings;
        return;
    }

    // Direct touch support + horizontal swipe gesture (pages in grid / next-prev in 1-row!)
    if (in.touch_pressed) {
        touch_start_pos_ = in.touch_pos;
        touch_tracking_ = true;
    }
    if (in.touch_released && touch_tracking_) {
        touch_tracking_ = false;
        float dx = in.touch_pos.x - touch_start_pos_.x;
        float dy = in.touch_pos.y - touch_start_pos_.y;
        if (n > 0 && std::abs(dx) >= 64.0f && std::abs(dx) > std::abs(dy) * 1.4f) {
            int step = (rows == 1) ? 1 : (rows * cols);
            int dir = (dx < 0.0f) ? 1 : -1;
            int target = std::clamp(session_.selected_index + dir * step, 0, n - 1);
            if (target != session_.selected_index) {
                session_.selected_index = target;
                session_.docket_expanded = false;
                focus_on_dock_ = false;
                platform_.play_sfx(rows > 1 ? "page_change" : "navigate");
            }
            sync_state_from_selection();
            return;
        }

        // Treat short release as a tap
        if (last_right_pill_rect_.contains(in.touch_pos.x, in.touch_pos.y)) {
            platform_.play_sfx("status_open");
            quick_cursor_ = 0;
            overlay_ = AppOverlay::QuickSettings;
            return;
        }
        int slot = dock_hit(last_dock_rect_, in.touch_pos);
        if (slot >= 0) {
            dock_index_ = slot;
            focus_on_dock_ = true;
            open_shortcut(dock_items(settings_.iisu_dock)[slot].action);
            return;
        }
        for (const auto& hb : pinned_hits_) {
            if (hb.rect.contains(in.touch_pos.x, in.touch_pos.y)) {
                widget_cursor_ = hb.item_index;
                activate_widget(settings_.widgets[widget_cursor_]);
                return;
            }
        }
        for (const auto& hb : last_tile_rects_) {
            if (hb.rect.contains(in.touch_pos.x, in.touch_pos.y)) {
                focus_on_dock_ = false;
                if (session_.selected_index == hb.item_index) {
                    activate_selected_item(false);
                } else {
                    session_.selected_index = hb.item_index;
                    platform_.play_sfx("navigate");
                }
                break;
            }
        }
        sync_state_from_selection();
        return;
    }
    if (focus_on_dock_) {
        constexpr int kDockSlots = 6;
        if (has_action(in.pressed, Action::Left)) {
            dock_index_ = (dock_index_ + kDockSlots - 1) % kDockSlots;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Right)) {
            dock_index_ = (dock_index_ + 1) % kDockSlots;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, settings_.dock_on_top ? Action::Down : Action::Up) ||
                   has_action(in.pressed, Action::Cancel)) {
            focus_on_dock_ = false;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Confirm)) {
            open_shortcut(dock_items(settings_.iisu_dock)[dock_index_].action);
        }
        return;
    }

    if (n == 0) {
        if (has_action(in.pressed, Action::Up) || has_action(in.pressed, Action::Down))
            focus_on_dock_ = true;
        return;
    }

    const bool docket_mode = (rows == 1 && settings_.one_row_style == OneRowStyle::Docket);
    if (docket_mode) {
        const auto& top = active_items_[static_cast<size_t>(session_.selected_index)];
        auto sub = top.is_folder ? library_.items_in_folder(top.folder_id) : std::vector<const GameItem*>{};

        if (has_action(in.pressed, Action::Left)) {
            session_.selected_index = (session_.selected_index + n - 1) % n;
            session_.docket_sub_index = 0;
            session_.docket_expanded = false;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Right)) {
            session_.selected_index = (session_.selected_index + 1) % n;
            session_.docket_sub_index = 0;
            session_.docket_expanded = false;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Down)) {
            if (!sub.empty()) {
                if (!session_.docket_expanded) {
                    session_.docket_expanded = true;
                    session_.docket_sub_index = 0;
                    platform_.play_sfx("folder_open");
                } else if (session_.docket_sub_index + 1 < static_cast<int>(sub.size())) {
                    ++session_.docket_sub_index;
                    platform_.play_sfx("navigate");
                } else if (!settings_.dock_on_top) {
                    focus_on_dock_ = true;
                    platform_.play_sfx("navigate");
                }
            } else if (!settings_.dock_on_top) {
                focus_on_dock_ = true;
                platform_.play_sfx("navigate");
            }
        } else if (has_action(in.pressed, Action::Up)) {
            if (session_.docket_expanded) {
                if (session_.docket_sub_index > 0) {
                    --session_.docket_sub_index;
                    platform_.play_sfx("navigate");
                } else {
                    session_.docket_expanded = false;
                    platform_.play_sfx("back");
                }
            } else if (settings_.dock_on_top) {
                focus_on_dock_ = true;
                platform_.play_sfx("navigate");
            }
        }
    } else {
        int cur = session_.selected_index;
        int next = cur;
        if (has_action(in.pressed, Action::Left)) {
            next = std::max(0, cur - 1);
        } else if (has_action(in.pressed, Action::Right)) {
            next = std::min(n - 1, cur + 1);
        } else if (has_action(in.pressed, Action::Up)) {
            if (rows > 1 && cur - cols >= 0) next = cur - cols;
            else if (settings_.dock_on_top) { focus_on_dock_ = true; platform_.play_sfx("navigate"); return; }
        } else if (has_action(in.pressed, Action::Down)) {
            if (rows > 1 && cur + cols < n) next = cur + cols;
            else if (!settings_.dock_on_top) { focus_on_dock_ = true; platform_.play_sfx("navigate"); return; }
        }

        if (next != cur) {
            const int per_page = std::max(1, rows * cols);
            const bool changed_page = (rows > 1 && (cur / per_page) != (next / per_page));
            if (edit_grid_mode_ && edit_picked_index_ >= 0) {
                std::swap(active_items_[static_cast<size_t>(cur)],
                          active_items_[static_cast<size_t>(next)]);
                edit_picked_index_ = next;
                if (session_.active_folder_id.empty()) library_.home_items = active_items_;
            }
            session_.selected_index = next;
            platform_.play_sfx(changed_page ? "page_change" : "navigate");
        }
    }

    if (has_action(in.pressed, Action::L1)) cycle_zoom(-1);
    if (has_action(in.pressed, Action::R1)) cycle_zoom(1);

    if (has_action(in.pressed, Action::Info)) {
        if (const auto* sel = selected_item(); sel && !sel->is_folder) {
            platform_.play_sfx("hero_info_on");
            game_info_tab_ = 0;
            game_info_tabs_open_ = false;
            refresh_selected_trophies();
            overlay_ = AppOverlay::GameInfo;
        }
    } else if (has_action(in.pressed, Action::Menu)) {
        platform_.play_sfx(settings_.iisu_dock ? "iisu_context" : "context_menu");
        menu_cursor_ = 0;
        overlay_ = AppOverlay::ItemMenu;
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (edit_grid_mode_) {
            if (edit_picked_index_ < 0) {
                edit_picked_index_ = session_.selected_index;
                edit_undo_snapshot_ = active_items_;
                platform_.play_sfx("pickup");
                toast_msg_ = "Tile picked up - move with D-pad, Confirm to drop";
                toast_timer_ = 2.0f;
            } else {
                edit_picked_index_ = -1;
                if (session_.active_folder_id.empty()) {
                    user_meta_.home_order.clear();
                    for (const auto& hi : library_.home_items) user_meta_.home_order.push_back(hi.id);
                    save_user_meta(platform_.data_root(), user_meta_);
                }
                platform_.play_sfx("place");
                toast_msg_ = "Tile order saved";
                toast_timer_ = 1.6f;
            }
        } else {
            activate_selected_item(/*bypass_info=*/false);
        }
    } else if (has_action(in.pressed, Action::Cancel)) {
        if (edit_grid_mode_) {
            if (edit_picked_index_ >= 0 && !edit_undo_snapshot_.empty()) {
                active_items_ = edit_undo_snapshot_;
                if (session_.active_folder_id.empty()) library_.home_items = active_items_;
                edit_picked_index_ = -1;
                toast_msg_ = "Move undone";
                toast_timer_ = 1.5f;
            } else {
                edit_grid_mode_ = false;
                toast_msg_ = "Exited Edit Grid";
                toast_timer_ = 1.5f;
            }
            platform_.play_sfx("back");
        } else if (session_.docket_expanded) {
            session_.docket_expanded = false;
            platform_.play_sfx("back");
        } else if (!session_.active_folder_id.empty()) {
            exit_folder();
        }
    }


    sync_state_from_selection();
}

void LauncherApp::handle_game_info_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel)) {
        if (game_info_tabs_open_) {
            game_info_tabs_open_ = false;
            platform_.play_sfx("hero_info_off");
        } else {
            overlay_ = detail_index_ >= 0 ? detail_parent_ : AppOverlay::None;
            platform_.play_sfx("hero_info_off");
        }
    } else if (has_action(in.pressed, Action::Info)) {
        game_info_tabs_open_ = !game_info_tabs_open_;
        if (game_info_tabs_open_) refresh_selected_trophies();
        platform_.play_sfx(game_info_tabs_open_ ? "hero_info_on" : "hero_info_off");
    } else if (has_action(in.pressed, Action::Left) || has_action(in.pressed, Action::L1)) {
        game_info_tabs_open_ = true;
        game_info_tab_ = (game_info_tab_ + 3) % 4;
        if (game_info_tab_ == 2) refresh_selected_trophies();
        platform_.play_sfx("hero_info_tab");
    } else if (has_action(in.pressed, Action::Right) || has_action(in.pressed, Action::R1)) {
        game_info_tabs_open_ = true;
        game_info_tab_ = (game_info_tab_ + 1) % 4;
        if (game_info_tab_ == 2) refresh_selected_trophies();
        platform_.play_sfx("hero_info_tab");
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (const auto* sel = selected_item()) launch_item(*sel);
    } else if (in.touch_pressed) {
        if (!game_info_tabs_open_) {
            Rect back_pill{28, 370, 56, 34};
            Rect play_btn{760, 368, 172, 38};
            if (back_pill.contains(in.touch_pos.x, in.touch_pos.y)) {
                overlay_ = detail_index_ >= 0 ? detail_parent_ : AppOverlay::None;
                platform_.play_sfx("hero_info_off");
                return;
            }
            if (play_btn.contains(in.touch_pos.x, in.touch_pos.y)) {
                if (const auto* sel = selected_item()) launch_item(*sel);
                return;
            }
            for (int t = 0; t < 4; ++t) {
                Rect tb{744.0f + t * 48.0f, 417.0f, 38.0f, 36.0f};
                if (tb.contains(in.touch_pos.x, in.touch_pos.y)) {
                    game_info_tabs_open_ = true;
                    game_info_tab_ = t;
                    if (t == 2) refresh_selected_trophies();
                    platform_.play_sfx("hero_info_tab");
                    return;
                }
            }
        } else {
            for (int t = 0; t < 4; ++t) {
                Rect tr{68.0f + t * 202.0f, 68.0f, 192.0f, 36.0f};
                if (tr.contains(in.touch_pos.x, in.touch_pos.y)) {
                    game_info_tab_ = t;
                    if (t == 2) refresh_selected_trophies();
                    platform_.play_sfx("hero_info_tab");
                    return;
                }
            }
        }
    }
}

void LauncherApp::create_custom_folder() {
    std::string name;
    if (!platform_.prompt_text_input("New Custom Folder", "", name) || name.empty()) {
        name = "Custom Folder #" + std::to_string(custom_folders_.size() + 1);
    }
    FolderItem cf;
    cf.id = "custom_" + std::to_string(custom_folders_.size() + 1) + "_" +
            std::to_string(static_cast<long long>(std::time(nullptr)) % 10000);
    cf.name = name;
    cf.smart = false;
    cf.icon_name = "folder";
    cf.badge_color = kAccentPresets[custom_folders_.size() % kAccentPresets.size()].start;

    custom_folders_.push_back(cf);
    save_custom_folders(platform_.data_root(), custom_folders_);
    merge_custom_folders_into_library();
    rebuild_active_list();
    toast_msg_ = "Created Custom Folder: " + cf.name;
    toast_timer_ = 2.5f;
}

void LauncherApp::add_selected_to_custom_folder() {
    const auto* sel = selected_item();
    if (!sel || sel->is_folder) {
        toast_msg_ = "Select a game tile to add to a Custom Folder";
        toast_timer_ = 2.0f;
        return;
    }
    if (custom_folders_.empty()) {
        create_custom_folder();
    }
    FolderItem& target = custom_folders_.back();
    if (std::find(target.item_ids.begin(), target.item_ids.end(), sel->id) == target.item_ids.end()) {
        target.item_ids.push_back(sel->id);
        save_custom_folders(platform_.data_root(), custom_folders_);
        for (auto& lf : library_.folders) {
            if (lf.id == target.id) {
                lf.item_ids = target.item_ids;
                break;
            }
        }
        for (auto& hi : library_.home_items) {
            if (hi.is_folder && hi.folder_id == target.id) {
                hi.subtitle = std::to_string(target.item_ids.size()) +
                              (target.item_ids.size() == 1 ? " custom title" : " custom titles");
                break;
            }
        }
        rebuild_active_list();
        toast_msg_ = "Added " + sel->title + " to " + target.name;
    } else {
        toast_msg_ = sel->title + " is already in " + target.name;
    }
    toast_timer_ = 2.4f;
}

void LauncherApp::handle_start_menu_input(const InputState& in) {
    constexpr int kItems = 11;
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Start)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Up)) {
        menu_cursor_ = (menu_cursor_ + kItems - 1) % kItems;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(in.pressed, Action::Down)) {
        menu_cursor_ = (menu_cursor_ + 1) % kItems;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (menu_cursor_ == 5) {
            platform_.play_sfx(edit_grid_mode_ ? "back" : "open_edit");
        } else if (menu_cursor_ == 3 || menu_cursor_ == 4 || menu_cursor_ == 6) {
            platform_.play_sfx("select");
        }
        overlay_ = AppOverlay::None;
        switch (menu_cursor_) {
            case 0: open_shortcut(Shortcut::Search); break;
            case 1: start_scrape_all_missing(false); break;
            case 2: open_shortcut(Shortcut::Silk); break;
            case 3:
                sort_mode_ = static_cast<LibrarySortMode>((static_cast<int>(sort_mode_) + 1) % 4);
                rebuild_active_list();
                toast_msg_ = std::string("Sort Order: ") + sort_mode_name(sort_mode_);
                toast_timer_ = 2.0f;
                break;
            case 4:
                create_custom_folder();
                break;
            case 5:
                edit_grid_mode_ = !edit_grid_mode_;
                edit_picked_index_ = -1;
                toast_msg_ = edit_grid_mode_ ? "Edit Grid Mode: Confirm to pick up a tile" : "Exited Edit Grid";
                toast_timer_ = 2.5f;
                break;
            case 6:
                preset_cursor_ = 0;
                overlay_ = AppOverlay::Presets;
                break;
            case 7: open_shortcut(Shortcut::Log); break;
            case 8: open_shortcut(Shortcut::Picnic); break;
            case 9: open_shortcut(Shortcut::Settings); break;
            case 10:
                platform_.play_sfx("source_loading");
                picnic_shots_loaded_ = false;
                load_or_scan_library(/*force_rescan=*/true);
                rebuild_active_list();
                preload_initial_art();
                toast_msg_ = "Library rescanned (" + std::to_string(library_.games.size()) + " titles)";
                toast_timer_ = 2.0f;
                break;
        }
    }
}

void LauncherApp::handle_item_menu_input(const InputState& in) {
    constexpr int kItems = 7;
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Menu)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Up)) {
        menu_cursor_ = (menu_cursor_ + kItems - 1) % kItems;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(in.pressed, Action::Down)) {
        menu_cursor_ = (menu_cursor_ + 1) % kItems;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(in.pressed, Action::Confirm)) {
        const auto* sel = selected_item();
        overlay_ = AppOverlay::None;
        if (!sel) return;
        if (menu_cursor_ == 0) {
            activate_selected_item(/*bypass_info=*/true);
        } else if (menu_cursor_ == 1 && !sel->is_folder) {
            platform_.play_sfx("hero_info_on");
            game_info_tab_ = 0;
            game_info_tabs_open_ = true;
            refresh_selected_trophies();
            overlay_ = AppOverlay::GameInfo;
        } else if (menu_cursor_ == 2 && !sel->is_folder) {
            start_scrape_single(*sel);
        } else if (menu_cursor_ == 3 && !sel->is_folder) {
            platform_.play_sfx("select");
            player_cursor_ = 0;
            auto choices = available_players_for_platform(sel->platform);
            for (size_t i = 0; i < choices.size(); ++i) {
                if (choices[i].backend == sel->backend &&
                    (choices[i].core_name.empty() || choices[i].core_name == sel->core_name)) {
                    player_cursor_ = static_cast<int>(i);
                    break;
                }
            }
            overlay_ = AppOverlay::PlayerPicker;
        } else if (menu_cursor_ == 4 && !sel->is_folder) {
            if (auto* g = library_.find_game_mut(sel->id)) {
                g->favorite = !g->favorite;
                platform_.play_sfx(g->favorite ? (settings_.iisu_dock ? "favorite" : "silk_like") : "toggle_off");
                if (g->favorite) {
                    user_meta_.favorited_ids.insert(g->id);
                    user_meta_.unfavorited_ids.erase(g->id);
                } else {
                    user_meta_.unfavorited_ids.insert(g->id);
                    user_meta_.favorited_ids.erase(g->id);
                }
                save_user_meta(platform_.data_root(), user_meta_);
                apply_user_meta_to_library(library_, user_meta_);
                toast_msg_ = g->favorite ? ("Favorited " + g->title) : ("Unfavorited " + g->title);
                toast_timer_ = 2.0f;
            }
            rebuild_active_list();
        } else if (menu_cursor_ == 5 && !sel->is_folder) {
            platform_.play_sfx("select");
            add_selected_to_custom_folder();
        } else if (menu_cursor_ == 6) {
            platform_.play_sfx("pickup");
            edit_grid_mode_ = true;
            edit_picked_index_ = session_.selected_index;
            edit_undo_snapshot_ = active_items_;
            toast_msg_ = "Moving tile - D-pad to move, Confirm to place";
            toast_timer_ = 2.5f;
        }
    }
}

void LauncherApp::handle_settings_input(const InputState& in) {
    constexpr int kRows = 20;
    if (has_action(in.pressed, Action::Cancel)) {
        persist_state();
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
        return;
    }
    if (has_action(in.pressed, Action::Up)) {
        settings_cursor_ = (settings_cursor_ + kRows - 1) % kRows;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        settings_cursor_ = (settings_cursor_ + 1) % kRows;
        platform_.play_sfx("navigate");
    }

    int delta = 0;
    if (has_action(in.pressed, Action::Left)) delta = -1;
    else if (has_action(in.pressed, Action::Right) || has_action(in.pressed, Action::Confirm)) delta = 1;
    if (delta == 0) return;

    const bool is_action_row = (settings_cursor_ >= 12);
    if (is_action_row && !has_action(in.pressed, Action::Confirm) && settings_cursor_ != 13 && settings_cursor_ != 18) return;

    if (settings_cursor_ != 12 && settings_cursor_ != 14 && settings_cursor_ != 19)
        platform_.play_sfx(settings_cursor_ == 5 ? (delta > 0 ? "slider_up" : "slider_down") : "toggle");
    switch (settings_cursor_) {
        case 0:
            settings_.theme_mode = static_cast<ThemeMode>((static_cast<int>(settings_.theme_mode) + 3 + delta) % 3);
            blur_dirty_ = true;
            break;
        case 1:
            settings_.accent_index = (settings_.accent_index + static_cast<int>(kAccentPresets.size()) + delta) %
                                     static_cast<int>(kAccentPresets.size());
            blur_dirty_ = true;
            break;
        case 2:
            settings_.cursor_style = static_cast<CursorStyle>((static_cast<int>(settings_.cursor_style) + 3 + delta) % 3);
            break;
        case 3: {
            int total = static_cast<int>(custom_themes_.size()) + 1;
            int cur = active_custom_theme_idx_ + 1;
            cur = (cur + total + delta) % total;
            active_custom_theme_idx_ = cur - 1;
            if (active_custom_theme_idx_ >= 0) {
                const auto& t = custom_themes_[static_cast<size_t>(active_custom_theme_idx_)];
                if (t.theme_mode) settings_.theme_mode = *t.theme_mode;
                if (t.surface_material) settings_.surface_material = *t.surface_material;
                if (t.hero_style) settings_.hero_style = *t.hero_style;
                if (t.dock_on_top) settings_.dock_on_top = *t.dock_on_top;
            }
            blur_dirty_ = true;
            break;
        }
        case 4:
            settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
                ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
            blur_dirty_ = true;
            break;
        case 5:
            settings_.grid_rows = std::clamp(settings_.grid_rows + delta, 1, 5);
            break;
        case 6:
            settings_.one_row_style = static_cast<OneRowStyle>((static_cast<int>(settings_.one_row_style) + 4 + delta) % 4);
            break;
        case 7:
            settings_.hero_style = static_cast<HeroStyle>((static_cast<int>(settings_.hero_style) + 3 + delta) % 3);
            blur_dirty_ = true;
            break;
        case 8:
            settings_.dock_on_top = !settings_.dock_on_top;
            break;
        case 9:
            settings_.show_info_before_launch = !settings_.show_info_before_launch;
            break;
        case 10:
            settings_.mock_mode = !settings_.mock_mode;
            load_or_scan_library(/*force_rescan=*/false);
            rebuild_active_list();
            preload_initial_art();
            break;
        case 11:
            settings_.sound_enabled = !settings_.sound_enabled;
            if (!settings_.sound_enabled) platform_.play_sfx("toggle_off");
            platform_.set_sound_enabled(settings_.sound_enabled);
            break;
        case 12:
            start_scrape_all_missing(/*overwrite_all=*/false);
            return;
        case 13:
            settings_.scrape_source_mode = (settings_.scrape_source_mode + 3 + delta) % 3;
            break;
        case 14:
            start_launchbox_db_sync();
            return;
        case 15:
            scan_cursor_ = 0;
            overlay_ = AppOverlay::ScanSettings;
            break;
        case 16:
            overlay_ = AppOverlay::BlurPoc;
            break;
        case 17:
            runner_statuses_ = platform_.query_installed_runners();
            installed_runners_ = platform_.installed_runners_summary();
            return_plugin_status_ = platform_.detect_return_plugin();
            overlay_ = AppOverlay::Diagnostics;
            break;
        case 18:
            settings_.iisu_dock = !settings_.iisu_dock;
            dock_index_ = 0;
            break;
        case 19:
            open_shortcut(Shortcut::Widgets);
            break;
    }
    persist_state();
}

void LauncherApp::handle_silk_pod_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("silk_back");
        return;
    }
    auto snap = silk_worker_.snapshot();
    const auto& list = (silk_tab_ == 0) ? snap.themes : snap.assets;
    int count = static_cast<int>(list.size());

    if (has_action(in.pressed, Action::Left) || has_action(in.pressed, Action::Right) ||
        has_action(in.pressed, Action::L1) || has_action(in.pressed, Action::R1)) {
        silk_tab_ = (silk_tab_ + 1) % 2;
        silk_cursor_ = 0;
        platform_.play_sfx("silk_carousel");
    } else if (has_action(in.pressed, Action::Up) && count > 0) {
        silk_cursor_ = (silk_cursor_ + count - 1) % count;
        platform_.play_sfx("silk_cursor");
    } else if (has_action(in.pressed, Action::Down) && count > 0) {
        silk_cursor_ = (silk_cursor_ + 1) % count;
        platform_.play_sfx("silk_cursor");
    } else if (has_action(in.pressed, Action::Menu)) {
        platform_.play_sfx("silk_select");
        silk_worker_.fetch_catalog_async(platform_.data_root(), /*force_refresh=*/true);
        toast_msg_ = "Refreshing Silk Pod catalog...";
        toast_timer_ = 2.0f;
    } else if (has_action(in.pressed, Action::Confirm) && count > 0 && !snap.downloading_item) {
        int idx = std::clamp(silk_cursor_, 0, count - 1);
        platform_.play_sfx("silk_downloading");
        silk_worker_.download_and_install_async(platform_.data_root(), list[static_cast<size_t>(idx)]);
    }
}

void LauncherApp::handle_scrape_input(const InputState& in) {
    auto snap = scrape_worker_.snapshot();
    if (has_action(in.pressed, Action::Cancel)) {
        if (snap.active) {
            scrape_worker_.request_cancel();
            toast_msg_ = "Stopping scrape cleanly...";
            toast_timer_ = 1.8f;
        } else {
            overlay_ = AppOverlay::None;
        }
        platform_.play_sfx("grub_bye");
    } else if (has_action(in.pressed, Action::Menu)) {
        if (snap.active) {
            scrape_worker_.request_cancel();
            platform_.play_sfx("back");
        } else {
            start_scrape_all_missing(/*overwrite_all=*/true);
        }
    } else if (has_action(in.pressed, Action::Confirm) && !snap.active) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("select");
    }
}

void LauncherApp::handle_app_drawer_input(const InputState& in) {
    const int n = static_cast<int>(drawer_indices_.size());
    if (has_action(in.pressed, Action::Cancel) || (in.touch_released && in.touch_pos.y < 128)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("iisu_exit_apps");
        return;
    }
    if (n == 0) return;
    drawer_cursor_ = std::clamp(drawer_cursor_, 0, n - 1);
    bool confirm = has_action(in.pressed, Action::Confirm);
    if (in.touch_released) {
        for (const auto& hit : drawer_hits_) {
            if (!hit.rect.contains(in.touch_pos.x, in.touch_pos.y)) continue;
            confirm = drawer_cursor_ == hit.item_index;
            drawer_cursor_ = hit.item_index;
            if (!confirm) platform_.play_sfx("iisu_menu_nav");
            break;
        }
    }
    const int index = drawer_indices_[drawer_cursor_];
    if (has_action(in.pressed, Action::Info) || (confirm && shelf_ == Shelf::Trophies)) {
        open_game_details(index, AppOverlay::AppDrawer, shelf_ == Shelf::Trophies ? 2 : 0);
    } else if (confirm) {
        launch_item(library_.games[index]);
    } else {
        const int before = drawer_cursor_;
        if (has_action(in.pressed, Action::Left)) drawer_cursor_ = (before + n - 1) % n;
        if (has_action(in.pressed, Action::Right)) drawer_cursor_ = (before + 1) % n;
        if (has_action(in.pressed, Action::Up)) drawer_cursor_ = move_row(before, n, 6, -1);
        if (has_action(in.pressed, Action::Down)) drawer_cursor_ = move_row(before, n, 6, 1);
        if (drawer_cursor_ != before) platform_.play_sfx("iisu_menu_nav");
    }
}

void LauncherApp::handle_blur_poc_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Start)) {
        overlay_ = AppOverlay::None;
        blur_dirty_ = true;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Confirm) || has_action(in.pressed, Action::Select)) {
        settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
            ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
        blur_dirty_ = true;
        platform_.play_sfx("toggle");
    } else if (has_action(in.pressed, Action::Left) || has_action(in.pressed, Action::Right)) {
        settings_.theme_mode = static_cast<ThemeMode>((static_cast<int>(settings_.theme_mode) + 1) % 3);
        blur_dirty_ = true;
        platform_.play_sfx("navigate");
    }
}

void LauncherApp::handle_presets_input(const InputState& in) {
    int n = static_cast<int>(presets_.size());
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Menu)) {
        // Save current Home setup as a new custom preset!
        std::string name = "Custom Setup #" + std::to_string(presets_.size() + 1);
        presets_.push_back(capture_preset_from_settings(name, settings_));
        if (!save_home_presets(platform_.data_root(), presets_)) {
            presets_.pop_back();
            toast_msg_ = "Could not save your preset";
            toast_timer_ = 2.0f;
            return;
        }
        preset_cursor_ = static_cast<int>(presets_.size()) - 1;
        platform_.play_sfx("saving_end");
        toast_msg_ = "Saved Home Preset: " + name;
        toast_timer_ = 2.0f;
    } else if (n > 0) {
        if (has_action(in.pressed, Action::Up)) {
            preset_cursor_ = (preset_cursor_ + n - 1) % n;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Down)) {
            preset_cursor_ = (preset_cursor_ + 1) % n;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Confirm)) {
            apply_preset_to_settings(presets_[static_cast<size_t>(preset_cursor_)], settings_);
            blur_dirty_ = true;
            persist_state();
            overlay_ = AppOverlay::None;
            platform_.play_sfx("select");
            toast_msg_ = "Applied Preset: " + presets_[static_cast<size_t>(preset_cursor_)].name;
            toast_timer_ = 2.2f;
        }
    }
}

void LauncherApp::handle_log_pod_input(const InputState& in) {
    int n = static_cast<int>(most_played_.size());
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("log_back");
    } else if (n && (has_action(in.pressed, Action::Up) || has_action(in.pressed, Action::Down))) {
        log_cursor_ = (log_cursor_ + n + (has_action(in.pressed, Action::Up) ? -1 : 1)) % n;
        platform_.play_sfx("log_cursor");
    } else if (n && has_action(in.pressed, Action::Confirm)) {
        open_game_details(most_played_[log_cursor_], AppOverlay::LogPod, 3);
    }
}

void LauncherApp::handle_picnic_pod_input(const InputState& in) {
    int n = static_cast<int>(picnic_shots_.size());
    if (has_action(in.pressed, Action::Cancel)) {
        if (photo_fullscreen_) photo_fullscreen_ = false;
        else overlay_ = AppOverlay::None;
        platform_.play_sfx("picnic_back");
    } else if (n > 0 && (has_action(in.pressed, Action::Confirm) || in.touch_released)) {
        photo_fullscreen_ = !photo_fullscreen_;
        platform_.play_sfx(photo_fullscreen_ ? "picnic_select" : "picnic_back");
    } else if (n > 0) {
        if (has_action(in.pressed, Action::Left)) {
            picnic_cursor_ = (picnic_cursor_ + n - 1) % n;
            platform_.play_sfx("picnic_cursor");
        } else if (has_action(in.pressed, Action::Right)) {
            picnic_cursor_ = (picnic_cursor_ + 1) % n;
            platform_.play_sfx("picnic_cursor");
        }
    }
}

void LauncherApp::handle_quick_settings_input(const InputState& in) {
    constexpr int kRows = 9;
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Select)) {
        sleep_armed_ = false;
        reboot_armed_ = false;
        overlay_ = AppOverlay::None;
        platform_.play_sfx("status_close");
    } else if (has_action(in.pressed, Action::Up)) {
        quick_cursor_ = (quick_cursor_ + kRows - 1) % kRows;
        sleep_armed_ = false;
        reboot_armed_ = false;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        quick_cursor_ = (quick_cursor_ + 1) % kRows;
        sleep_armed_ = false;
        reboot_armed_ = false;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Confirm) || has_action(in.pressed, Action::Left) ||
               has_action(in.pressed, Action::Right)) {
        int delta = has_action(in.pressed, Action::Left) ? -1 : 1;
        if (quick_cursor_ == 0) {
            platform_.play_sfx(delta > 0 ? "slider_up" : "slider_down");
        } else {
            platform_.play_sfx("toggle");
        }
        switch (quick_cursor_) {
            case 0: {
                int vol = platform_.get_system_volume();
                platform_.set_system_volume(std::clamp(vol + delta * 2, 0, 30));
                break;
            }
            case 1:
                settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
                    ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
                blur_dirty_ = true;
                break;
            case 2:
                settings_.theme_mode = static_cast<ThemeMode>((static_cast<int>(settings_.theme_mode) + 3 + delta) % 3);
                blur_dirty_ = true;
                break;
            case 3:
                settings_.dock_on_top = !settings_.dock_on_top;
                break;
            case 4:
                settings_.sound_enabled = !settings_.sound_enabled;
                platform_.set_sound_enabled(settings_.sound_enabled);
                break;
            case 5:
                settings_.mock_mode = !settings_.mock_mode;
                load_or_scan_library(/*force_rescan=*/false);
                rebuild_active_list();
                preload_initial_art();
                break;
            case 6:
                export_rtl_theme_if_active();
                break;
            case 7:
                if (has_action(in.pressed, Action::Confirm)) {
                    if (!sleep_armed_) {
                        sleep_armed_ = true;
                        reboot_armed_ = false;
                        toast_msg_ = "Press Confirm again to enter Standby (Sleep)";
                        toast_timer_ = 2.5f;
                    } else {
                        sleep_armed_ = false;
                        persist_state();
                        if (!platform_.request_sleep()) {
                            toast_msg_ = "Sleep requested (simulated on Desktop)";
                            toast_timer_ = 2.2f;
                        }
                    }
                }
                break;
            case 8:
                if (has_action(in.pressed, Action::Confirm)) {
                    if (!reboot_armed_) {
                        reboot_armed_ = true;
                        sleep_armed_ = false;
                        toast_msg_ = "Press Confirm again to Reboot PS Vita";
                        toast_timer_ = 2.5f;
                    } else {
                        reboot_armed_ = false;
                        persist_state();
                        if (!platform_.request_reboot()) {
                            toast_msg_ = "Reboot requested (simulated on Desktop)";
                            toast_timer_ = 2.2f;
                        }
                    }
                }
                break;
        }
        persist_state();
    }
}

const std::vector<const GameItem*>& LauncherApp::search_results() {
    // Reuse the same result set for input and painting until the filter or
    // library changes. Rebuilding the library invalidates all item addresses.
    if (cached_search_platform_ != search_platform_filter_ || cached_query_ != search_query_) {
        search_results_ = filter_game_items(library_.games, search_query_, search_platform_filter_);
        cached_query_ = search_query_;
        cached_search_platform_ = search_platform_filter_;
    }
    return search_results_;
}

void LauncherApp::handle_search_input(const InputState& in) {
    static constexpr int kFilters[9] = {
        -1,
        static_cast<int>(PlatformKind::PsVita),
        static_cast<int>(PlatformKind::Psp),
        static_cast<int>(PlatformKind::Ps1),
        static_cast<int>(PlatformKind::Nds),
        static_cast<int>(PlatformKind::N3ds),
        static_cast<int>(PlatformKind::Gba),
        static_cast<int>(PlatformKind::Snes),
        static_cast<int>(PlatformKind::N64),
    };

    uint32_t actions = in.pressed;
    if (in.touch_released) {
        const auto [x,y] = in.touch_pos;
        if (search_bar_.contains(x,y)) {
            const bool clear = !search_query_.empty() && x >= search_bar_.x + search_bar_.w - 178 &&
                               x < search_bar_.x + search_bar_.w - 118;
            actions |= static_cast<uint32_t>(clear ? Action::Menu : Action::Info);
        } else if (y >= 140 && y < 506) {
            for (const auto& hit : search_hits_) {
                if (!hit.rect.contains(x,y)) continue;
                if (hit.item_index == search_cursor_) actions |= static_cast<uint32_t>(Action::Confirm);
                else {
                    search_cursor_ = hit.item_index;
                    platform_.play_sfx("iisu_menu_nav");
                }
                break;
            }
        }
        for (int i=0; i<9; ++i) {
            if (!search_chips_[i].contains(x,y)) continue;
            search_platform_filter_ = kFilters[i];
            search_cursor_ = 0;
            platform_.play_sfx("iisu_key_click");
            return;
        }
    }

    if (has_action(actions, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("iisu_exit_apps");
        return;
    }

    if (in.backspace_pressed && !search_query_.empty()) {
        size_t pos = search_query_.size() - 1;
        while (pos && (static_cast<unsigned char>(search_query_[pos]) & 0xC0) == 0x80) --pos;
        search_query_.erase(pos);
        search_cursor_ = 0;
        platform_.play_sfx("back");
    }
    if (!in.typed_chars.empty()) {
        for (char c : in.typed_chars) {
            if (c >= 32 && c < 127 && search_query_.size() < 32) {
                search_query_.push_back(c);
            }
        }
        search_cursor_ = 0;
        platform_.play_sfx("iisu_key_click");
    }

    if (has_action(actions, Action::Info)) {
        // Trigger Vita SceImeDialog OSK (no-op on Desktop where keyboard typing works directly)
        std::string edited;
        if (platform_.prompt_text_input("Search Library", search_query_, edited)) {
            search_query_ = edited;
            search_cursor_ = 0;
            platform_.play_sfx("iisu_key_click");
        } else if (!platform_.is_vita_hardware_build()) {
            toast_msg_ = "Type on the keyboard to filter";
            toast_timer_ = 2.0f;
        }
    } else if (has_action(actions, Action::Menu)) {
        search_query_.clear();
        search_platform_filter_ = -1;
        search_cursor_ = 0;
        platform_.play_sfx("pop");
    } else if (has_action(actions, Action::L1) || has_action(actions, Action::R1)) {
        int cur_idx = 0;
        for (int i = 0; i < 9; ++i) {
            if (kFilters[i] == search_platform_filter_) { cur_idx = i; break; }
        }
        int delta = has_action(actions, Action::L1) ? -1 : 1;
        cur_idx = (cur_idx + 9 + delta) % 9;
        search_platform_filter_ = kFilters[cur_idx];
        search_cursor_ = 0;
        platform_.play_sfx("iisu_key_click");
    }

    const auto& matches = search_results();
    int n = static_cast<int>(matches.size());
    if (n <= 0) {
        search_cursor_ = 0;
        return;
    }
    search_cursor_ = std::clamp(search_cursor_, 0, n - 1);
    if (has_action(actions, Action::Left)) {
        search_cursor_ = (search_cursor_ + n - 1) % n;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(actions, Action::Right)) {
        search_cursor_ = (search_cursor_ + 1) % n;
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(actions, Action::Up)) {
        search_cursor_ = move_row(search_cursor_, n, 2, -1);
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(actions, Action::Down)) {
        search_cursor_ = move_row(search_cursor_, n, 2, 1);
        platform_.play_sfx("iisu_menu_nav");
    } else if (has_action(actions, Action::Confirm)) {
        GameItem chosen = *matches[static_cast<size_t>(search_cursor_)];
        overlay_ = AppOverlay::None;
        launch_item(chosen);
    }
}

void LauncherApp::handle_player_picker_input(const InputState& in) {
    const auto* sel = selected_item();
    if (!sel || sel->is_folder) {
        overlay_ = AppOverlay::None;
        return;
    }
    auto choices = available_players_for_platform(sel->platform);
    const int n_players = static_cast<int>(choices.size());
    const bool has_adr_opts = (sel->platform == PlatformKind::Psp || sel->platform == PlatformKind::Ps1);
    const int total_rows = n_players + (has_adr_opts ? 3 : 0);

    if (has_action(in.pressed, Action::Cancel) || total_rows == 0) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
        return;
    }
    player_cursor_ = std::clamp(player_cursor_, 0, total_rows - 1);
    if (has_action(in.pressed, Action::Up)) {
        player_cursor_ = (player_cursor_ + total_rows - 1) % total_rows;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        player_cursor_ = (player_cursor_ + 1) % total_rows;
        platform_.play_sfx("navigate");
    } else if (player_cursor_ < n_players && has_action(in.pressed, Action::Confirm)) {
        const auto& pick = choices[static_cast<size_t>(player_cursor_)];
        PlayerOverride ov;
        auto existing = player_overrides_.find(sel->id);
        if (existing != player_overrides_.end()) ov = existing->second;
        ov.backend = pick.backend;
        ov.core_name = pick.core_name;
        player_overrides_[sel->id] = ov;
        save_player_overrides(platform_.data_root(), player_overrides_);
        apply_player_overrides(library_, player_overrides_);
        rebuild_active_list();
        restore_selection_from_state();
        overlay_ = AppOverlay::None;
        platform_.play_sfx("select");
        toast_msg_ = "Player set: " + pick.label;
        toast_timer_ = 2.4f;
    } else if (has_adr_opts && player_cursor_ >= n_players) {
        int delta = 0;
        if (has_action(in.pressed, Action::Left)) delta = -1;
        else if (has_action(in.pressed, Action::Right) || has_action(in.pressed, Action::Confirm)) delta = 1;
        if (delta == 0) return;

        PlayerOverride ov;
        auto existing = player_overrides_.find(sel->id);
        if (existing != player_overrides_.end()) {
            ov = existing->second;
        } else {
            ov.backend = sel->backend;
            ov.core_name = sel->core_name;
            ov.adrenaline_driver = sel->adrenaline_driver;
            ov.adrenaline_cpu = sel->adrenaline_cpu;
            ov.adrenaline_high_mem = sel->adrenaline_high_mem;
        }

        int adr_row = player_cursor_ - n_players;
        if (adr_row == 0) {
            ov.adrenaline_driver = static_cast<uint8_t>((ov.adrenaline_driver + 3 + delta) % 3);
        } else if (adr_row == 1) {
            ov.adrenaline_cpu = (ov.adrenaline_cpu == 6) ? 0 : 6;
        } else if (adr_row == 2) {
            ov.adrenaline_high_mem = static_cast<uint8_t>((ov.adrenaline_high_mem + 3 + delta) % 3);
        }
        player_overrides_[sel->id] = ov;
        save_player_overrides(platform_.data_root(), player_overrides_);
        apply_player_overrides(library_, player_overrides_);
        rebuild_active_list();
        restore_selection_from_state();
        platform_.play_sfx("toggle");
    }
}

void LauncherApp::handle_scan_settings_input(const InputState& in) {
    static constexpr PlatformKind kEditableSystems[6] = {
        PlatformKind::Ps1,
        PlatformKind::Gba,
        PlatformKind::Snes,
        PlatformKind::N64,
        PlatformKind::Nds,
        PlatformKind::N3ds,
    };
    constexpr int kRows = 10;

    if (has_action(in.pressed, Action::Cancel)) {
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
        overlay_ = AppOverlay::Settings;
        platform_.play_sfx("back");
        return;
    }
    if (has_action(in.pressed, Action::Up)) {
        scan_cursor_ = (scan_cursor_ + kRows - 1) % kRows;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        scan_cursor_ = (scan_cursor_ + 1) % kRows;
        platform_.play_sfx("navigate");
    }

    if (has_action(in.pressed, Action::Menu) && scan_cursor_ >= 3 && scan_cursor_ <= 8) {
        int pk = static_cast<int>(kEditableSystems[scan_cursor_ - 3]);
        rom_scan_cfg_.custom_rom_dirs.erase(pk);
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
        platform_.play_sfx("back");
        toast_msg_ = "Reset ROM directory to Auto (RetroFlow + ux0:roms)";
        toast_timer_ = 2.2f;
        return;
    }

    int delta = 0;
    if (has_action(in.pressed, Action::Left)) delta = -1;
    else if (has_action(in.pressed, Action::Right) || has_action(in.pressed, Action::Confirm)) delta = 1;
    if (delta == 0) return;

    platform_.play_sfx("toggle");
    if (scan_cursor_ == 0) {
        const auto& parts = supported_vita_partitions();
        int idx = 0;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (parts[i] == rom_scan_cfg_.adrenaline_partition) { idx = static_cast<int>(i); break; }
        }
        idx = (idx + static_cast<int>(parts.size()) + delta) % static_cast<int>(parts.size());
        rom_scan_cfg_.adrenaline_partition = parts[static_cast<size_t>(idx)];
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
    } else if (scan_cursor_ == 1) {
        rom_scan_cfg_.scan_retroflow_dirs = !rom_scan_cfg_.scan_retroflow_dirs;
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
    } else if (scan_cursor_ == 2) {
        rom_scan_cfg_.scan_retroarch_playlists = !rom_scan_cfg_.scan_retroarch_playlists;
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
    } else if (scan_cursor_ >= 3 && scan_cursor_ <= 8) {
        if (has_action(in.pressed, Action::Confirm)) {
            PlatformKind p = kEditableSystems[scan_cursor_ - 3];
            int pk = static_cast<int>(p);
            std::string cur = rom_scan_cfg_.custom_rom_dirs.count(pk) ? rom_scan_cfg_.custom_rom_dirs[pk] : "ux0:roms/";
            std::string edited;
            if (platform_.prompt_text_input(std::string(platform_short_name(p)) + " ROM Folder", cur, edited)) {
                if (edited.empty()) rom_scan_cfg_.custom_rom_dirs.erase(pk);
                else rom_scan_cfg_.custom_rom_dirs[pk] = edited;
                save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
                toast_msg_ = "Saved " + std::string(platform_short_name(p)) + " ROM path";
                toast_timer_ = 2.2f;
            } else {
                toast_msg_ = "Edit rom_dirs.ini on Desktop (Vita opens OSK here)";
                toast_timer_ = 2.2f;
            }
        }
    } else if (scan_cursor_ == 9 && has_action(in.pressed, Action::Confirm)) {
        save_rom_scan_config(platform_.data_root(), rom_scan_cfg_);
        load_or_scan_library(/*force_rescan=*/true);
        rebuild_active_list();
        preload_initial_art();
        overlay_ = AppOverlay::None;
        toast_msg_ = "Rescanned library (" + std::to_string(library_.games.size()) + " titles)";
        toast_timer_ = 2.4f;
    }
}

void LauncherApp::run_hardware_self_check() {
    persist_state();
    LauncherSettings s_verify{};
    SavedSessionState st_verify{};
    bool state_ok = load_settings_and_state(platform_.data_root(), s_verify, st_verify);

    AdrenalineBootConfig ab{};
    ab.rom_path = "ux0:pspemu/ISO/Checkpoint1Test.iso";
    auto bin = build_adrenaline_boot_bin(ab);
    bool boot_ok = (bin.size() == 320 && bin[0x2C] == 'B' && bin[0x2D] == 'B' &&
                    bin[0x2E] == 'D' && bin[0x2F] == '1');

    runner_statuses_ = platform_.query_installed_runners();
    installed_runners_ = platform_.installed_runners_summary();
    return_plugin_status_ = platform_.detect_return_plugin();

    int found = 0;
    for (const auto& r : runner_statuses_) {
        if (r.installed) ++found;
    }
    diag_self_check_msg_ =
        std::string("Self-Check: state.ini=") + (state_ok ? "OK" : "FAIL") +
        " | Adrenaline boot.bin(320B/BBD1)=" + (boot_ok ? "OK" : "FAIL") +
        " | Emulators=" + std::to_string(found) + "/" + std::to_string(runner_statuses_.size());
    toast_msg_ = diag_self_check_msg_;
    toast_timer_ = 3.0f;
}

void LauncherApp::handle_diagnostics_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::Settings;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Confirm)) {
        platform_.play_sfx("select");
        run_hardware_self_check();
    } else if (has_action(in.pressed, Action::Menu)) {
        settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
            ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
        blur_dirty_ = true;
        persist_state();
        platform_.play_sfx("toggle");
    }
}

void LauncherApp::handle_mock_running_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Confirm) ||
        has_action(in.pressed, Action::Start)) {
        int delta_sec = std::max(1, static_cast<int>(std::round(mock_elapsed_sec_)));
        if (auto* g = library_.find_game_mut(mock_running_item_.id)) {
            g->playtime_seconds += delta_sec;
            user_meta_.playtime_seconds[g->id] = g->playtime_seconds;
            save_user_meta(platform_.data_root(), user_meta_);
            apply_user_meta_to_library(library_, user_meta_);
        }
        load_settings_and_state(platform_.data_root(), settings_, session_);
        rebuild_active_list();
        restore_selection_from_state();
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
        toast_msg_ = "Returned from " + mock_running_item_.title + " (state restored)";
        toast_timer_ = 3.0f;
    }
}

void LauncherApp::activate_selected_item(bool bypass_info) {
    const auto* sel = selected_item();
    if (!sel) return;
    press_bounce_ = 1.0f;

    if (sel->is_folder) {
        enter_folder(sel->folder_id);
        return;
    }
    if (settings_.show_info_before_launch && !bypass_info) {
        platform_.play_sfx("hero_info_on");
        game_info_tab_ = 0;
        game_info_tabs_open_ = false;
        refresh_selected_trophies();
        overlay_ = AppOverlay::GameInfo;
        return;
    }
    launch_item(*sel);
}

void LauncherApp::launch_item(const GameItem& item) {
    const char* sfx = item.platform == PlatformKind::Homebrew ? "iisu_app"
                     : !item.rom_path.empty() ? "iisu_rom" : "iisu_game";
    platform_.play_sfx(settings_.iisu_dock ? sfx : "launch");

    // Vita exits immediately on success. Stage return state first and restore it if rejected.
    const auto previous = session_;
    auto it = user_meta_.last_played_epoch.find(item.id);
    const bool had_record = it != user_meta_.last_played_epoch.end();
    const auto previous_time = had_record ? it->second : 0;
    session_.last_launched_id = item.id;
    session_.last_launched_title = item.title;
    session_.last_launch_epoch = static_cast<int64_t>(std::time(nullptr));
    user_meta_.last_played_epoch[item.id] = session_.last_launch_epoch;
    save_user_meta(platform_.data_root(), user_meta_);
    persist_state();

    LaunchResult res = platform_.launch_game(item, settings_.mock_mode || library_.using_mock_data);
    if (res.simulated) {
        mock_running_item_ = item;
        mock_launch_uri_ = res.uri_or_command;
        mock_elapsed_sec_ = 0.0f;
        overlay_ = AppOverlay::MockRunningGame;
    } else if (!res.ok) {
        session_ = previous;
        if (had_record) user_meta_.last_played_epoch[item.id] = previous_time;
        else user_meta_.last_played_epoch.erase(item.id);
        save_user_meta(platform_.data_root(), user_meta_);
        persist_state();
        toast_msg_ = res.message;
        toast_timer_ = 3.5f;
    }
    update_widget_stats();
}

void LauncherApp::enter_folder(const std::string& folder_id) {
    if (!library_.find_folder(folder_id)) return;
    session_.active_folder_id = folder_id;
    session_.selected_index = 0;
    session_.docket_expanded = false;
    prev_grid_page_ = 0;
    page_slide_x_.reset(0.0f);
    folder_zoom_.reset(0.88f);
    folder_alpha_ = 0.0f;
    home_enter_anim_ = 0.30f;
    rebuild_active_list();
    platform_.play_sfx("folder_open");
    persist_state();
}

void LauncherApp::exit_folder() {
    std::string prev_folder = session_.active_folder_id;
    session_.active_folder_id.clear();
    prev_grid_page_ = 0;
    page_slide_x_.reset(0.0f);
    folder_zoom_.reset(1.08f);
    folder_alpha_ = 0.0f;
    home_enter_anim_ = 0.35f;
    rebuild_active_list();
    for (size_t i = 0; i < active_items_.size(); ++i) {
        if (active_items_[i].folder_id == prev_folder) {
            session_.selected_index = static_cast<int>(i);
            break;
        }
    }
    platform_.play_sfx("back");
    persist_state();
}

void LauncherApp::cycle_zoom(int delta) {
    int next = std::clamp(settings_.grid_rows + delta, 1, 5);
    if (next == settings_.grid_rows) return;
    settings_.grid_rows = next;
    session_.docket_expanded = false;
    cursor_initialized_ = false;
    folder_zoom_.reset(delta > 0 ? 1.07f : 0.92f);
    platform_.play_sfx(delta > 0 ? "zoom_out" : "zoom_in");
    toast_msg_ = "Grid Zoom: " + std::to_string(settings_.grid_rows) +
                 (settings_.grid_rows == 1 ? std::string(" Row (") + one_row_style_name(settings_.one_row_style) + ")"
                                           : " Rows");
    toast_timer_ = 1.8f;
    persist_state();
}

void LauncherApp::draw_soft_shadow(Rect r, float radius, const ThemePalette& pal) {
    // Single lightweight rounded drop shadow (50% fewer circle vertices on PS Vita!)
    renderer_.draw_rect({r.x - 1.0f, r.y + 3.5f, r.w + 2.0f, r.h + 2.0f},
                        pal.shadow, radius + 1.5f);
}

void LauncherApp::draw_cocoon_cursor(Rect r, float radius, Color col, CursorStyle style) {
    // Exact 1-quad ripped Cocoon highlightselection.png / corner arcs cursor (locked 60 FPS on Vita!)
    TextureId cur_tex = get_ui_texture(style == CursorStyle::Corner ? "cursor_corners" : "cursor_outlined");
    if (cur_tex != kInvalidTexture) {
        float breath = (style == CursorStyle::Animated) ? std::sin(anim_time_ * 4.6f) : 0.0f;
        // Leave the two-row captions clear of the glow even at peak expansion.
        float expand = (settings_.grid_rows == 2 ? .138f : .155f) + breath * .006f;
        Rect cr{
            r.x - r.w * expand,
            r.y - r.h * expand,
            r.w * (1.0f + expand * 2.0f),
            r.h * (1.0f + expand * 2.0f),
        };
        float alpha = (style == CursorStyle::Animated) ? (0.93f + 0.07f * breath) : 0.97f;
        renderer_.draw_textured_rect(cr, cur_tex, col.with_alpha(alpha));
        return;
    }

    // Fallback outline if texture absent
    renderer_.draw_rect_outline({r.x - 2.0f, r.y - 2.0f, r.w + 4.0f, r.h + 4.0f}, col, 3.8f, radius + 2.0f);
}

void LauncherApp::draw_cocoon_row_selection(Rect row, Color accent, const ThemePalette& pal, float radius) {
    // Exact Cocoon settingsss2.png / silkss3.png glowing card border selection (zero ugly flat solid bars!)
    float pulse = 0.88f + 0.12f * std::sin(anim_time_ * 4.4f);
    renderer_.draw_rect({row.x - 4.0f, row.y - 4.0f, row.w + 8.0f, row.h + 8.0f},
                        accent.with_alpha(0.22f * pulse), radius + 4.0f);
    Color card_fill = pal.is_light ? Color{1.0f, 1.0f, 1.0f, 1.0f} : Color::from_hex(0x232C3E, 0.98f);
    renderer_.draw_rect(row, card_fill, radius);
    renderer_.draw_rect_outline(row, accent.with_alpha(0.96f), 3.0f, radius);
}

void LauncherApp::draw_cocoon_screen_header(const ThemePalette& pal, const std::string& title,
                                            const std::string& back_icon,
                                            const std::string& right_label,
                                            const std::string& right_icon,
                                            Color right_bg) {
    SystemTelemetry tel = platform_.telemetry();
    const char* bk_btn = tel.enter_is_circle ? "X" : "O";

    // Authentic Cocoon floating top-left pill: [O <-] + bold title (matching settingsss2.png / logss2.png / silkss2.png!)
    Rect bp{22.0f, 14.0f, 68.0f, 36.0f};
    draw_soft_shadow(bp, 18.0f, pal);
    renderer_.draw_rect(bp, pal.is_light ? Color{0.92f, 0.94f, 0.97f, 0.96f} : Color::from_hex(0x252E40, 0.96f), 18.0f);
    renderer_.draw_rect({bp.x + 8.0f, bp.y + 7.0f, 22.0f, 22.0f},
                        pal.is_light ? Color::from_hex(0x8893A4) : Color::from_hex(0x52607A), 11.0f);
    renderer_.draw_text(bp.x + 19.0f, bp.y + 11.0f, bk_btn, 11.5f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    renderer_.draw_textured_rect({bp.x + 38.0f, bp.y + 9.0f, 18.0f, 18.0f},
                                 get_ui_texture(back_icon == "home" ? "iisu_flat_home" : "iisu_back"),
                                 back_icon == "home" ? Color{1,1,1,1} : pal.text_primary);

    renderer_.draw_text(bp.x + bp.w + 16.0f, bp.y + 6.0f, title, 21.0f, pal.text_primary, TextAlign::Left, true);

    if (!right_label.empty()) {
        float icon_w = right_icon.empty() ? 0.0f : 22.0f;
        float rw = renderer_.measure_text(right_label, 13.0f, true) + 34.0f + icon_w;
        Rect rp{config::kScreenWidth - 22.0f - rw, 14.0f, rw, 36.0f};
        draw_soft_shadow(rp, 18.0f, pal);
        bool custom_col = (right_bg.a > 0.05f);
        Color bg = custom_col ? right_bg : (pal.is_light ? Color{1, 1, 1, 0.96f} : Color::from_hex(0x252E40, 0.96f));
        Color fg = custom_col ? Color{1, 1, 1, 1} : pal.text_primary;
        renderer_.draw_rect(rp, bg, 18.0f);
        float tx = rp.x + 16.0f;
        if (!right_icon.empty()) {
            renderer_.draw_textured_rect({tx, rp.y + 9.0f, 18.0f, 18.0f}, get_icon(right_icon), fg);
            tx += 24.0f;
        }
        renderer_.draw_text(tx, rp.y + 9.5f, right_label, 13.0f, fg, TextAlign::Left, true);
    }
}

void LauncherApp::draw_cocoon_slider(Rect track, float frac, Color accent, const ThemePalette& pal) {
    float f = std::clamp(frac, 0.0f, 1.0f);
    renderer_.draw_rect(track, pal.badge_bg, track.h * 0.5f);
    float fill_w = std::max(track.h, track.w * f);
    renderer_.draw_rect({track.x, track.y, fill_w, track.h}, accent, track.h * 0.5f);

    float kx = track.x + track.w * f;
    float ky = track.y + track.h * 0.5f;
    TextureId knob = get_ui_texture("sliderhandle");
    if (knob != kInvalidTexture) {
        renderer_.draw_textured_rect({kx - 11.0f, ky - 11.0f, 22.0f, 22.0f}, knob, accent);
    } else {
        renderer_.draw_rect({kx - 8.0f, ky - 8.0f, 16.0f, 16.0f}, accent, 8.0f);
    }
}

void LauncherApp::draw_cocoon_tile(Rect tile, const GameItem& item, const ThemePalette& pal,
                                   bool is_sel, bool is_picked) {
    const float rad = std::clamp(tile.w * 0.21f, 10.0f, 24.0f);

    if (item.is_folder) {
        // 100% REAL RIPPED COCOON 3D PUFFY FOLDER PNG (folder_mint..folder_wisteria) + real platform vector!
        TextureId shadow_tex = get_ui_texture("iconshadow");
        if (shadow_tex != kInvalidTexture && pal.is_light) {
            Rect sr{tile.x - tile.w * 0.19f, tile.y - tile.h * 0.13f,
                    tile.w * 1.38f, tile.h * 1.38f};
            renderer_.draw_textured_rect(sr, shadow_tex, Color{1, 1, 1, 0.88f});
        } else {
            draw_soft_shadow(tile, rad, pal);
        }

        TextureId folder_tex = get_folder_texture(item);
        if (folder_tex != kInvalidTexture) {
            renderer_.draw_textured_rect(tile, folder_tex, {1, 1, 1, 1});
        } else {
            renderer_.draw_gradient_rect(tile, item.accent_color, item.accent_color, rad);
        }

        // Large centered crisp white real Cocoon platform/category glyph inside the puffy folder body
        std::string icon_key = "folder";
        if (item.folder_id == "smart_favorites") icon_key = "star";
        else if (item.folder_id.rfind("smart_", 0) == 0) icon_key = platform_icon_name(item.platform);

        float isz = tile.w * 0.50f;
        float iy = tile.y + tile.h * 0.54f - isz * 0.5f;  // sits naturally below the smooth top-left folder tab
        Rect ir{tile.x + (tile.w - isz) * 0.5f, iy, isz, isz};
        // Subtle soft shadow behind glyph for tactile 3D pop
        renderer_.draw_textured_rect({ir.x, ir.y + 1.5f, ir.w, ir.h}, get_icon(icon_key), Color{0, 0, 0, 0.14f});
        renderer_.draw_textured_rect(ir, get_icon(icon_key), Color{1, 1, 1, 0.98f});
    } else {
        // Real Cocoon 1:1 square game tile using the ripped iconshadow.png + iconbg.png 3D beveled frame!
        TextureId shadow_tex = get_ui_texture("iconshadow");
        TextureId bg_tex = get_ui_texture("iconbg");

        if (shadow_tex != kInvalidTexture && pal.is_light) {
            Rect sr{tile.x - tile.w * 0.19f, tile.y - tile.h * 0.15f,
                    tile.w * 1.38f, tile.h * 1.38f};
            renderer_.draw_textured_rect(sr, shadow_tex, Color{1, 1, 1, 0.95f});
        } else {
            draw_soft_shadow(tile, rad, pal);
        }

        if (bg_tex != kInvalidTexture) {
            Color frame_tint = pal.is_light ? Color{1, 1, 1, 1} : pal.tile_frame;
            renderer_.draw_textured_rect(tile, bg_tex, frame_tint);
        } else {
            renderer_.draw_rect(tile, pal.tile_frame, rad);
        }

        float frame = std::clamp(tile.w * 0.068f, 4.0f, 8.0f);
        Rect art{tile.x + frame, tile.y + frame, tile.w - frame * 2.0f, tile.h - frame * 2.0f};
        float fade_a = 1.0f;
        TextureId cov = get_texture(item.cover_path, &fade_a);
        if (cov == kInvalidTexture || fade_a < 0.99f) {
            // Clean platform-tinted tile underneath while cover fades smoothly in!
            renderer_.draw_rect(art, item.accent_color.with_alpha(0.85f), std::max(5.0f, rad - frame));
            float isz = art.w * 0.44f;
            renderer_.draw_textured_rect({art.x + (art.w - isz) * 0.5f, art.y + (art.h - isz) * 0.5f, isz, isz},
                                         get_icon(platform_icon_name(item.platform)), Color{1, 1, 1, 0.85f});
        }
        if (cov != kInvalidTexture) {
            renderer_.draw_textured_rect(art, cov, {1, 1, 1, fade_a}, std::max(5.0f, rad - frame));
        }

        if (item.favorite && tile.w >= 64.0f) {
            Rect badge{art.x + art.w - 22.0f, art.y + 5.0f, 18.0f, 18.0f};
            renderer_.draw_rect(badge, Color{0.0f, 0.0f, 0.0f, 0.45f}, 9.0f);
            renderer_.draw_textured_rect({badge.x + 3.0f, badge.y + 3.0f, 12.0f, 12.0f},
                                         get_icon("star"), pal.warning);
        }
    }

    if (is_picked) {
        TextureId eb = get_ui_texture("editbadge");
        if (eb != kInvalidTexture) {
            renderer_.draw_textured_rect({tile.x - 6.0f, tile.y - 6.0f, 26.0f, 26.0f}, eb, {1, 1, 1, 1});
        }
    }

    if (is_sel) {
        Color cur_col = is_picked ? pal.warning : pal.cursor_glow;
        draw_cocoon_cursor(tile, rad, cur_col, settings_.cursor_style);
    }
}

void LauncherApp::draw_wrapped_text(float x, float y, float max_w, const std::string& text,
                                    float font_px, Color color, int max_lines) {
    if (text.empty() || max_lines <= 0) return;
    std::string word;
    std::string line;
    int line_idx = 0;
    float line_h = font_px * 1.42f;

    auto flush_line = [&](const std::string& ln) {
        if (line_idx < max_lines) {
            renderer_.draw_text(x, y + line_idx * line_h, ln, font_px, color);
            ++line_idx;
        }
    };

    for (size_t i = 0; i <= text.size(); ++i) {
        char c = (i < text.size()) ? text[i] : ' ';
        if (c == ' ' || c == '\n' || i == text.size()) {
            if (!word.empty()) {
                std::string candidate = line.empty() ? word : (line + " " + word);
                if (!line.empty() && renderer_.measure_text(candidate, font_px, false) > max_w) {
                    if (line_idx + 1 >= max_lines) {
                        flush_line(line + "...");
                        return;
                    }
                    flush_line(line);
                    line = word;
                } else {
                    line = candidate;
                }
                word.clear();
            }
            if (c == '\n' && !line.empty()) {
                flush_line(line);
                line.clear();
                if (line_idx >= max_lines) return;
            }
        } else {
            word.push_back(c);
        }
    }
    if (!line.empty() && line_idx < max_lines) {
        flush_line(line);
    }
}

void LauncherApp::render_backdrop(const ThemePalette& pal, bool for_blur_capture) {
    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    renderer_.draw_gradient_rect(full, pal.bg_top, pal.bg_bottom);

    if (overlay_ == AppOverlay::BlurPoc) {
        draw_iisu_backdrop(pal, "detail", .28f);
        float wave = std::sin(anim_time_ * 1.1f) * 32.0f;
        renderer_.draw_rect({40, 40, 260, 260}, pal.accent_start.with_alpha(0.80f), 130.0f);
        renderer_.draw_rect({640 + wave, 90, 260, 260}, Color::from_hex(0xFF6B7B, 0.78f), 130.0f);
        renderer_.draw_rect({320 - wave, 260, 320, 210}, Color::from_hex(0x4F92FF, 0.72f), 105.0f);
        for (int i = 0; i < 16; ++i) {
            Color stripe = (i % 2 == 0) ? Color::from_rgba8(255, 255, 255, 48)
                                        : Color::from_rgba8(0, 0, 0, 28);
            renderer_.draw_rect({static_cast<float>(i * 60), 0, 24, 544}, stripe);
        }
        return;
    }

    // Real ripped Cocoon diagonal diamond wallpaper (pinned in ui_cache_, never evicted!)
    if (settings_.theme_mode != ThemeMode::Oled) {
        TextureId wp = get_ui_texture(pal.is_light ? "wallpaper_light" : "wallpaper_dark");
        if (wp != kInvalidTexture) {
            renderer_.draw_textured_rect(full, wp, {1, 1, 1, 1});
        }
    }

    // Custom Silk Pod / theme.json wallpaper if active
    if (active_custom_theme_idx_ >= 0 &&
        active_custom_theme_idx_ < static_cast<int>(custom_themes_.size())) {
        const auto& ct = custom_themes_[static_cast<size_t>(active_custom_theme_idx_)];
        if (!ct.wallpaper_main_path.empty()) {
            TextureId cwp = get_texture(ct.wallpaper_main_path);
            if (cwp != kInvalidTexture) {
                renderer_.draw_textured_rect(full, cwp, Color{1, 1, 1, pal.is_light ? 0.55f : 0.45f});
            }
        }
    }

    // Fullscreen ambient hero wash when user picks HeroStyle::Fullscreen (or for frosted glass blur capture)
    const auto* sel = selected_item();
    if (sel && !sel->is_folder &&
        (settings_.hero_style == HeroStyle::Fullscreen || for_blur_capture)) {
        TextureId hero_tex = get_texture(sel->hero_path);
        if (hero_tex != kInvalidTexture) {
            renderer_.draw_textured_rect(full, hero_tex, Color{1, 1, 1, pal.is_light ? 0.34f : 0.56f});
            renderer_.draw_gradient_rect(full, pal.bg_top.with_alpha(pal.is_light ? 0.38f : 0.25f),
                                         pal.bg_bottom.with_alpha(pal.is_light ? 0.80f : 0.84f));
        }
    }
}

void LauncherApp::render_home(const ThemePalette& pal) {
    last_tile_rects_.clear();
    pinned_hits_.clear();

    const bool docket_mode = (settings_.grid_rows == 1 && settings_.one_row_style == OneRowStyle::Docket);
    const bool show_top_banner = (!docket_mode && settings_.hero_style != HeroStyle::None);

    float top_offset = settings_.dock_on_top ? 70.0f : 56.0f;

    if (show_top_banner) {
        // Real Cocoon Single-Screen Top Banner Hero Section (full-bleed game/folder showcase!)
        float banner_y = settings_.dock_on_top ? 68.0f : 0.0f;
        float banner_h = settings_.dock_on_top ? 132.0f : 190.0f;
        if (session_.active_folder_id.empty() && !edit_grid_mode_ && selected_item()) {
            for (int i = 0; i < kWidgetCount && pinned_hits_.size() < 2; ++i) {
                if (!widget_hidden(settings_, settings_.widgets[i]))
                    pinned_hits_.push_back({pinned_rect(settings_.dock_on_top, static_cast<int>(pinned_hits_.size())), i});
            }
        }
        render_hero(pal, {0.0f, banner_y, static_cast<float>(config::kScreenWidth), banner_h});
        for (const auto& hit : pinned_hits_)
            render_widget(pal, settings_.widgets[hit.item_index], hit.rect, true);
        top_offset = banner_y + banner_h + 10.0f;
    }

    // Float Cocoon Top-Left & Top-Right Status Capsules ON TOP of the Top Banner (matching real Cocoon!)
    render_status_bar(pal);

    if (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled) {
        Rect warn{24, top_offset, config::kScreenWidth - 48.0f, 28.0f};
        renderer_.draw_rect(warn, pal.danger.with_alpha(0.95f), 14.0f);
        renderer_.draw_text(warn.x + 14, warn.y + 6,
                            "WARNING: Both VitaAutoLauncher & Return-to-Launcher detected! Remove one to prevent freezes.",
                            12.0f, Color{1, 1, 1, 1}, TextAlign::Left, true);
        top_offset += 34.0f;
    }

    float bottom_limit = settings_.dock_on_top ? (config::kScreenHeight - 52.0f) : (config::kScreenHeight - 70.0f);
    Rect grid_rect{24.0f, top_offset,
                   config::kScreenWidth - 48.0f,
                   std::max(140.0f, bottom_limit - top_offset)};
    renderer_.opacity(window_ease(folder_alpha_));
    render_grid_area(pal, grid_rect);
    renderer_.opacity(1.f);

    render_dock(pal);
    if (settings_.corner_hints) render_corner_hints(pal);
}

void LauncherApp::render_status_bar(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    float ent = std::clamp(home_enter_anim_, 0.0f, 1.0f);
    float ent_ease = 1.0f - (1.0f - ent) * (1.0f - ent) * (1.0f - ent);
    float enter_offset = (1.0f - ent_ease) * (settings_.dock_on_top ? 28.0f : -28.0f);
    float y = (settings_.dock_on_top ? (config::kScreenHeight - 50.0f) : 12.0f) + enter_offset;
    const float pill_h = 40.0f;
    const float pill_r = 20.0f;

    // Bigger, cleaner Top-Left Corner Pill ([L] + Cocoon Icon + Title, or Back + Folder Name)
    bool in_folder = !session_.active_folder_id.empty();
    std::string label = config::kDisplayName;
    if (in_folder) {
        if (const auto* f = library_.find_folder(session_.active_folder_id)) {
            label = f->name;
        }
    }
    if (library_.using_mock_data && !in_folder) label += "  [MOCK]";
    if (edit_grid_mode_) label += "  [EDIT]";

    float left_w = std::clamp(renderer_.measure_text(label, 15.0f, true) + 92.0f, 168.0f, 450.0f);
    Rect left_pill{18.0f, y, left_w, pill_h};
    draw_soft_shadow(left_pill, pill_r, pal);
    renderer_.draw_glass_panel(left_pill, pal.pill_bg, pal.glass_rim, pill_r, settings_.surface_material);

    Rect lbadge{left_pill.x + 8.0f, left_pill.y + 7.0f, 28.0f, 26.0f};
    renderer_.draw_rect(lbadge, pal.is_light ? Color::from_hex(0x232B3A) : Color{1, 1, 1, 0.16f}, 13.0f);
    renderer_.draw_text(lbadge.x + 14.0f, lbadge.y + 5.5f, in_folder ? (tel.enter_is_circle ? "X" : "O") : "L",
                        12.5f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    if (in_folder) {
        renderer_.draw_textured_rect({lbadge.x + 34.0f, left_pill.y + 11.0f, 18.0f, 18.0f},
                                     get_ui_texture("iisu_back"), pal.text_primary);
    } else {
        renderer_.draw_textured_rect({lbadge.x + 33.0f, left_pill.y + 9.0f, 22.0f, 22.0f},
                                     get_icon("cocoon"), pal.accent_start);
    }
    renderer_.draw_text(left_pill.x + 68.0f, left_pill.y + 10.5f, label, 15.0f, pal.text_primary, TextAlign::Left, true);

    // Optional Sort chip next to folder header
    if (in_folder) {
        std::string sort_txt = sort_mode_name(sort_mode_);
        float sw = renderer_.measure_text(sort_txt, 13.5f, true) + 48.0f;
        Rect spill{left_pill.x + left_pill.w + 10.0f, y, sw, pill_h};
        draw_soft_shadow(spill, pill_r, pal);
        renderer_.draw_glass_panel(spill, pal.pill_bg, pal.glass_rim, pill_r, settings_.surface_material);
        renderer_.draw_textured_rect({spill.x + 14.0f, spill.y + 11.0f, 18.0f, 18.0f},
                                     get_icon("sort"), pal.text_primary);
        renderer_.draw_text(spill.x + 36.0f, spill.y + 11.0f, sort_txt, 13.5f, pal.text_primary, TextAlign::Left, true);
    } else if (settings_.hero_style == HeroStyle::None || settings_.hero_style == HeroStyle::Fullscreen) {
        if (const auto* sel = selected_item()) {
            std::string title_txt = sel->title.substr(0, 28);
            float cw = std::clamp(renderer_.measure_text(title_txt, 14.5f, true) + 44.0f, 176.0f, 340.0f);
            Rect center_pill{(config::kScreenWidth - cw) * 0.5f, y, cw, pill_h};
            draw_soft_shadow(center_pill, pill_r, pal);
            renderer_.draw_glass_panel(center_pill, pal.pill_bg, pal.glass_rim, pill_r, settings_.surface_material);
            renderer_.draw_text(center_pill.x + center_pill.w * 0.5f, center_pill.y + 11.0f,
                                title_txt, 14.5f, pal.text_primary, TextAlign::Center, true);
        }
    }

    // Bigger, cleaner Top-Right Corner Status Pill ([R] + Wi-Fi + Dynamic Battery + % + Clock)
    std::string pct_str = std::to_string(tel.battery_percent) + "%";
    float pct_w = renderer_.measure_text(pct_str, 14.0f, true);
    float clk_w = renderer_.measure_text(tel.clock_text, 14.5f, true);
    float right_w = 28.0f + 14.0f + 26.0f + 26.0f + pct_w + 16.0f + clk_w + 28.0f;
    Rect right_pill{config::kScreenWidth - 18.0f - right_w, y, right_w, pill_h};
    last_right_pill_rect_ = right_pill;
    draw_soft_shadow(right_pill, pill_r, pal);
    renderer_.draw_glass_panel(right_pill, pal.pill_bg, pal.glass_rim, pill_r, settings_.surface_material);

    float rx = right_pill.x + 8.0f;
    Rect rbadge{rx, right_pill.y + 7.0f, 28.0f, 26.0f};
    renderer_.draw_rect(rbadge, pal.is_light ? Color::from_hex(0x232B3A) : Color{1, 1, 1, 0.16f}, 13.0f);
    renderer_.draw_text(rbadge.x + 14.0f, rbadge.y + 5.5f, "R", 12.5f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    rx += 38.0f;

    Color wifi_col = tel.wifi_connected ? Color::from_hex(0x4A98FF) : pal.text_secondary;
    renderer_.draw_textured_rect({rx, right_pill.y + 10.0f, 20.0f, 20.0f},
                                 tel.wifi_connected ? get_ui_texture("iisu_wifi") : get_icon("no_internet"), wifi_col);
    rx += 26.0f;

    const char* bat_ic = tel.battery_charging ? "battery_charging"
                       : (tel.battery_percent >= 80 ? "battery"
                       : (tel.battery_percent >= 55 ? "battery_75"
                       : (tel.battery_percent >= 30 ? "battery_50" : "battery_25")));
    Color bat_col = (tel.battery_percent < 10) ? pal.danger
                  : (tel.battery_percent < 20 ? pal.warning : pal.success);
    if (tel.battery_percent < 10 && static_cast<int>(anim_time_ * 3.0f) % 2 == 0) {
        bat_col = pal.danger.with_alpha(0.4f);
    }
    TextureId battery = settings_.iisu_dock ? get_ui_texture(battery_art(tel.battery_percent, tel.battery_charging)) : kInvalidTexture;
    if (battery) {
        renderer_.draw_textured_rect({rx-2, right_pill.y+8, 24, 24}, battery, bat_col);
    } else {
        renderer_.draw_textured_rect({rx, right_pill.y + 10.0f, 20.0f, 20.0f}, get_icon(bat_ic), bat_col);
    }
    rx += 25.0f;

    renderer_.draw_text(rx, right_pill.y + 11.5f, pct_str, 14.0f, bat_col, TextAlign::Left, true);
    rx += pct_w + 15.0f;
    renderer_.draw_text(rx, right_pill.y + 11.0f, tel.clock_text, 14.5f, pal.text_primary, TextAlign::Left, true);
}

void LauncherApp::render_hero(const ThemePalette& pal, Rect area) {
    const auto* sel = selected_item();
    renderer_.push_clip(area);

    if (!sel) {
        renderer_.draw_gradient_rect(area, pal.accent_start, pal.accent_end);
        renderer_.draw_text(area.x + area.w * 0.5f, area.y + area.h * 0.55f,
                            "No titles found - enable Mock Mode in Settings or Rescan Library.",
                            16.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
        renderer_.pop_clip();
        return;
    }

    auto draw_banner_bg = [&](bool is_folder, const std::string& hero_path, Color accent,
                              const std::string& icon_key, float alpha, float scale_mul) {
        if (alpha <= 0.01f) return;
        Rect zoomed{
            area.x - area.w * (scale_mul - 1.0f) * 0.5f,
            area.y - area.h * (scale_mul - 1.0f) * 0.5f,
            area.w * scale_mul,
            area.h * scale_mul,
        };
        if (is_folder) {
            Color top_c{
                std::min(1.0f, accent.r * 1.15f + 0.08f),
                std::min(1.0f, accent.g * 1.15f + 0.08f),
                std::min(1.0f, accent.b * 1.15f + 0.08f),
                alpha,
            };
            Color bot_c{accent.r * 0.72f, accent.g * 0.72f, accent.b * 0.72f, alpha};
            renderer_.draw_gradient_rect(area, top_c, bot_c);

            TextureId wp = get_ui_texture("wallpaper_mint");
            if (wp != kInvalidTexture) {
                renderer_.draw_textured_rect(zoomed, wp, Color{1.0f, 1.0f, 1.0f, 0.14f * alpha});
            }
            float wm_sz = std::min(136.0f, area.h * 0.76f) * scale_mul;
            renderer_.draw_textured_rect({area.x + area.w - wm_sz - 34.0f, area.y + area.h - wm_sz + 8.0f, wm_sz, wm_sz},
                                         get_icon(icon_key), Color{1, 1, 1, 0.22f * alpha});
        } else {
            float tex_fade = 1.0f;
            TextureId hero_tex = get_texture(hero_path, &tex_fade);
            Color c1 = accent.with_alpha(alpha);
            Color c2{accent.r * 0.45f, accent.g * 0.45f, accent.b * 0.55f, alpha};
            if (hero_tex == kInvalidTexture || tex_fade < 0.99f) {
                renderer_.draw_gradient_rect(area, c1, c2);
            }
            if (hero_tex != kInvalidTexture) {
                renderer_.draw_textured_rect(zoomed, hero_tex, {1, 1, 1, alpha * tex_fade});
            }
        }
    };

    std::string cur_icon = "folder";
    if (sel->folder_id == "smart_favorites") cur_icon = "star";
    else if (sel->folder_id.rfind("smart_", 0) == 0) cur_icon = platform_icon_name(sel->platform);

    // Smooth easeOutCubic crossfade + subtle Ken-Burns settle between previous and current hero banner!
    float f = std::clamp(hero_fade_, 0.0f, 1.0f);
    float ease_f = 1.0f - (1.0f - f) * (1.0f - f) * (1.0f - f);
    if (ease_f < 0.99f && (prev_hero_is_folder_ || !prev_hero_path_.empty())) {
        draw_banner_bg(prev_hero_is_folder_, prev_hero_path_, prev_hero_color_, prev_hero_icon_, 1.0f, 1.0f);
        draw_banner_bg(sel->is_folder, sel->hero_path, sel->accent_color, cur_icon, ease_f, hero_scale_);
    } else {
        draw_banner_bg(sel->is_folder, sel->hero_path, sel->accent_color, cur_icon, 1.0f, hero_scale_);
    }

    // Subtle top + bottom scrims so white Cocoon typography pops crisply over ANY artwork
    float slide_y = hero_title_slide_;
    float text_a = std::clamp(0.30f + 0.70f * ease_f, 0.0f, 1.0f);

    if (sel->is_folder) {
        renderer_.draw_gradient_rect({area.x, area.y + area.h * 0.45f, area.w, area.h * 0.55f},
                                     Color{0, 0, 0, 0.0f}, Color{0, 0, 0, 0.28f});

        float title_y = area.y + area.h - 82.0f + slide_y;
        renderer_.draw_text(27.0f, title_y + 1.5f, fit_label(sel->title, pinned_hits_.empty() ? 655.f : 548.f, 27.5f), 27.5f, Color{0, 0, 0, 0.30f * text_a}, TextAlign::Left, true);
        renderer_.draw_text(26.0f, title_y, fit_label(sel->title, pinned_hits_.empty() ? 655.f : 548.f, 27.5f), 27.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);

        float pill_y = area.y + area.h - 40.0f + slide_y * 0.55f;
        float px = 26.0f;

        float cw = renderer_.measure_text(sel->subtitle, 13.0f, true) + 44.0f;
        renderer_.draw_rect({px, pill_y, cw, 28.0f}, Color{1, 1, 1, 0.95f * text_a}, 14.0f);
        renderer_.draw_textured_rect({px + 10.0f, pill_y + 6.0f, 16.0f, 16.0f}, get_icon(cur_icon), sel->accent_color.with_alpha(text_a));
        renderer_.draw_text(px + 32.0f, pill_y + 6.0f, sel->subtitle, 13.0f, Color::from_hex(0x252D3D, text_a), TextAlign::Left, true);
        px += cw + 10.0f;

        SystemTelemetry tel = platform_.telemetry();
        std::string open_hint = std::string("Press ") + (tel.enter_is_circle ? "O" : "X") + " to open";
        float hh = 36.0f;
        float hy = pill_y + 14.0f - hh * 0.5f;
        float hw = renderer_.measure_text(open_hint, 14.5f, true) + 58.0f;
        renderer_.draw_rect({px, hy, hw, hh}, Color{0, 0, 0, 0.42f * text_a}, hh * 0.5f);
        renderer_.draw_rect_outline({px, hy, hw, hh}, Color{1, 1, 1, 0.22f * text_a}, 1.2f, hh * 0.5f);
        renderer_.draw_rect({px + 5.0f, hy + 4.0f, 28.0f, 28.0f}, Color{1, 1, 1, 0.92f * text_a}, 14.0f);
        renderer_.draw_text(px + 19.0f, hy + 10.0f, tel.enter_is_circle ? "O" : "X", 13.0f,
                            Color::from_hex(0x1C1F27, text_a), TextAlign::Center, true);
        renderer_.draw_text(px + 41.0f, hy + 9.0f, open_hint, 14.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);
    } else {
        renderer_.draw_gradient_rect({area.x, area.y, area.w, 54.0f},
                                     Color{0.04f, 0.06f, 0.10f, 0.34f}, Color{0.04f, 0.06f, 0.10f, 0.0f});
        renderer_.draw_gradient_rect({area.x, area.y + area.h * 0.36f, area.w, area.h * 0.64f},
                                     Color{0.05f, 0.07f, 0.12f, 0.0f}, Color{0.05f, 0.07f, 0.12f, 0.86f});

        // If a LaunchBox Clear Logo is scraped for this game, float it cleanly on the Hero Banner!
        if (!sel->logo_path.empty() && pinned_hits_.empty()) {
            float logo_fade = 1.0f;
            TextureId logo_tex = get_texture(sel->logo_path, &logo_fade);
            if (logo_tex != kInvalidTexture) {
                Rect lrect{area.x + area.w - 256.0f, area.y + 44.0f + slide_y * 0.4f, 224.0f, 92.0f};
                renderer_.draw_textured_rect(lrect, logo_tex, {1, 1, 1, text_a * logo_fade});
            }
        }

        float title_y = area.y + area.h - 82.0f + slide_y;
        renderer_.draw_text(27.0f, title_y + 2.0f, fit_label(sel->title, pinned_hits_.empty() ? 655.f : 548.f, 26.5f), 26.5f, Color{0, 0, 0, 0.55f * text_a}, TextAlign::Left, true);
        renderer_.draw_text(26.0f, title_y, fit_label(sel->title, pinned_hits_.empty() ? 655.f : 548.f, 26.5f), 26.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);

        float pill_y = area.y + area.h - 40.0f + slide_y * 0.55f;
        float px = 26.0f;

        // 1. Real Cocoon Bottom-Left (i) [Sq] Info Pill (matching frame_000.png!)
        Rect ipill{px, pill_y, 66.0f, 28.0f};
        renderer_.draw_rect(ipill, Color{1, 1, 1, 0.95f * text_a}, 14.0f);
        renderer_.draw_textured_rect({ipill.x + 8.0f, ipill.y + 6.0f, 16.0f, 16.0f},
                                     get_icon("info"), Color::from_hex(0x252D3D, text_a));
        renderer_.draw_rect({ipill.x + 30.0f, ipill.y + 5.0f, 28.0f, 18.0f}, Color::from_hex(0x252D3D, text_a), 9.0f);
        renderer_.draw_text(ipill.x + 44.0f, ipill.y + 7.0f, "Sq", 11.0f, Color{1, 1, 1, text_a}, TextAlign::Center, true);
        px += ipill.w + 8.0f;

        // 2. Platform pill with real ripped platform icon
        std::string plat = platform_short_name(sel->platform);
        float pw = renderer_.measure_text(plat, 12.5f, true) + 40.0f;
        renderer_.draw_rect({px, pill_y, pw, 28.0f}, sel->accent_color.with_alpha(0.96f * text_a), 14.0f);
        renderer_.draw_textured_rect({px + 9.0f, pill_y + 6.0f, 16.0f, 16.0f},
                                     get_icon(platform_icon_name(sel->platform)), Color{1, 1, 1, text_a});
        renderer_.draw_text(px + 29.0f, pill_y + 6.5f, plat, 12.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);
        px += pw + 8.0f;

        // 3. Playtime pill
        std::string pt = format_playtime(sel->playtime_seconds);
        float tw = renderer_.measure_text(pt, 12.5f, true) + 38.0f;
        renderer_.draw_rect({px, pill_y, tw, 28.0f}, Color{0.08f, 0.11f, 0.18f, 0.74f * text_a}, 14.0f);
        renderer_.draw_textured_rect({px + 9.0f, pill_y + 6.0f, 15.0f, 15.0f},
                                     get_icon("stopwatch"), Color::from_hex(0x7AB6FF, text_a));
        renderer_.draw_text(px + 28.0f, pill_y + 6.5f, pt, 12.5f, Color{0.96f, 0.98f, 1.0f, text_a}, TextAlign::Left, true);
        px += tw + 8.0f;

        // 4. Trophies pill (when available)
        if (sel->trophies_total > 0) {
            std::string tr = std::to_string(sel->trophies_earned) + "/" + std::to_string(sel->trophies_total);
            float trw = renderer_.measure_text(tr, 12.5f, true) + 38.0f;
            renderer_.draw_rect({px, pill_y, trw, 28.0f}, Color{0.08f, 0.11f, 0.18f, 0.74f * text_a}, 14.0f);
            renderer_.draw_textured_rect({px + 9.0f, pill_y + 6.0f, 15.0f, 15.0f},
                                         get_icon("trophy"), pal.warning.with_alpha(text_a));
            renderer_.draw_text(px + 28.0f, pill_y + 6.5f, tr, 12.5f, Color::from_hex(0xFFE0A8, text_a), TextAlign::Left, true);
        }

        if (pinned_hits_.empty()) {
            // Bottom-right player backend badge
            std::string runner = launch_backend_display_name(sel->backend);
            float rw = renderer_.measure_text(runner, 12.0f, true) + 26.0f;
            renderer_.draw_rect({area.x + area.w - 22.0f - rw, pill_y, rw, 28.0f}, Color{0.08f, 0.11f, 0.18f, 0.74f * text_a}, 14.0f);
            renderer_.draw_text(area.x + area.w - 22.0f - rw * 0.5f, pill_y + 6.5f, runner, 12.0f,
                                Color{0.92f, 0.95f, 1.0f, text_a}, TextAlign::Center, true);
        }
    }

    // Crisp bottom divider rim separating Top Banner from Bottom Grid wallpaper
    renderer_.draw_rect({area.x, area.y + area.h - 2.0f, area.w, 2.0f},
                        pal.is_light ? Color{1.0f, 1.0f, 1.0f, 0.78f} : Color{1.0f, 1.0f, 1.0f, 0.18f});
    renderer_.pop_clip();
}

void LauncherApp::render_grid_area(const ThemePalette& pal, Rect area) {
    if (active_items_.empty()) return;

    if (settings_.grid_rows == 1) {
        switch (settings_.one_row_style) {
            case OneRowStyle::Standard:
                render_one_row_standard_or_carousel(pal, area, false);
                return;
            case OneRowStyle::Carousel:
                render_one_row_standard_or_carousel(pal, area, true);
                return;
            case OneRowStyle::CoverFlow:
                render_one_row_coverflow(pal, area);
                return;
            case OneRowStyle::Docket:
                render_one_row_docket(pal, area);
                return;
        }
    }

    const int rows = settings_.grid_rows;
    const int cols = (rows == 2 ? 6 : (rows == 3 ? 8 : (rows == 4 ? 10 : 12)));
    const int per_page = rows * cols;
    const int total = static_cast<int>(active_items_.size());
    const int total_pages = std::max(1, (total + per_page - 1) / per_page);
    const int cur_page = session_.selected_index / per_page;
    session_.page_index = cur_page;

    const float gap = (rows == 2) ? 14.0f : (rows == 3 ? 12.0f : 9.0f);
    const float label_h = (rows <= 2) ? 24.0f : 0.0f;
    const float page_dot_h = (total_pages > 1) ? 18.0f : 0.0f;
    const float avail_h = area.h - page_dot_h - 6.0f;

    // Enforce true 1:1 square Cocoon tiles with smooth folder/zoom spring scale!
    const float max_tile_w = (area.w - gap * (cols - 1)) / cols;
    const float max_tile_h = (avail_h - gap * (rows - 1)) / rows - label_h;
    const float base_tile_sz = std::floor(std::min(max_tile_w, max_tile_h));
    const float zoom_mul = std::clamp(folder_zoom_.value, 0.85f, 1.12f);
    const float tile_sz = base_tile_sz * zoom_mul;

    const float grid_w = cols * tile_sz + (cols - 1) * gap;
    const float grid_h = rows * (tile_sz + label_h) + (rows - 1) * gap;
    const float origin_x = area.x + (area.w - grid_w) * 0.5f + page_slide_x_.value;
    const float origin_y = area.y + std::max(2.0f, (avail_h - grid_h) * 0.5f);

    // Optional frosted glass grid tray in Fullscreen Hero + Glass mode (matching IMG_5936 aesthetic!)
    if (settings_.surface_material == SurfaceMaterial::Glass &&
        settings_.hero_style == HeroStyle::Fullscreen) {
        Rect tray{origin_x - 16.0f, origin_y - 12.0f, grid_w + 32.0f, grid_h + 24.0f};
        draw_soft_shadow(tray, 24.0f, pal);
        renderer_.draw_glass_panel(tray,
                                   pal.is_light ? Color{1.0f, 1.0f, 1.0f, 0.34f} : Color{0.08f, 0.11f, 0.18f, 0.42f},
                                   Color{1.0f, 1.0f, 1.0f, 0.24f}, 24.0f, SurfaceMaterial::Glass);
    }

    const int start_idx = cur_page * per_page;
    const int end_idx = std::min(total, start_idx + per_page);

    int deferred_sel_i = -1;
    Rect deferred_sel_tile{};

    auto draw_grid_slot = [&](int i, bool defer_if_selected) {
        int local = i - start_idx;
        int r = local / cols;
        int c = local % cols;
        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        bool is_picked = (edit_grid_mode_ && i == edit_picked_index_);

        // Smooth staggered wave entrance right as the animated loading screen parts!
        float enter_scale = 1.0f;
        float enter_dy = 0.0f;
        if (home_enter_anim_ < 0.999f) {
            float delay = std::min(0.45f, r * 0.08f + c * 0.045f);
            float lt = std::clamp((home_enter_anim_ - delay) / std::max(0.01f, 1.0f - delay), 0.0f, 1.0f);
            float ease = 1.0f - (1.0f - lt) * (1.0f - lt) * (1.0f - lt);
            enter_scale = 0.84f + 0.16f * ease;
            enter_dy = (1.0f - ease) * 22.0f;
        }

        float s_val = (local >= 0 && local < static_cast<int>(tile_scales_.size()))
            ? std::clamp(tile_scales_[static_cast<size_t>(local)].value, 0.94f, 1.14f)
            : (is_sel ? 1.075f : 1.0f);
        float hover_lift = std::max(0.0f, (s_val - 1.0f) / 0.075f) * 3.8f;
        float sz = tile_sz * s_val * enter_scale;
        float cx = origin_x + c * (tile_sz + gap) + (tile_sz - sz) * 0.5f;
        float cy = origin_y + r * (tile_sz + label_h + gap) + (tile_sz - sz) * 0.5f - hover_lift + enter_dy;
        Rect tile{cx, cy, sz, sz};
        float lbl_y = origin_y + r * (tile_sz + label_h + gap) + tile_sz + 8.5f + enter_dy;

        if (defer_if_selected && is_sel) {
            last_tile_rects_.push_back({tile, i});
            deferred_sel_i = i;
            deferred_sel_tile = tile;
            return;
        }
        if (!defer_if_selected) {
            // already recorded hit-box
        } else {
            last_tile_rects_.push_back({tile, i});
        }

        const auto& item = active_items_[static_cast<size_t>(i)];
        draw_cocoon_tile(tile, item, pal, false, is_picked);

        if (label_h > 0.0f) {
            const std::string lbl = fit_label(item.title, tile_sz + gap - 4, is_sel ? 13.5f : 13.f);
            renderer_.draw_text(tile.x + tile.w * 0.5f, lbl_y,
                                lbl, is_sel ? 13.5f : 13.0f,
                                is_sel ? pal.text_primary : pal.text_secondary,
                                TextAlign::Center, true);
        }
    };

    // Draw all unselected tiles first, then draw the focused tile + spring-gliding SDF cursor ON TOP!
    for (int i = start_idx; i < end_idx; ++i) {
        draw_grid_slot(i, true);
    }

    if (deferred_sel_i >= 0) {
        draw_grid_slot(deferred_sel_i, false);
        bool is_picked = (edit_grid_mode_ && deferred_sel_i == edit_picked_index_);

        if (!cursor_initialized_ || !startup_opts_.screenshot_path.empty()) {
            cursor_x_.reset(deferred_sel_tile.x);
            cursor_y_.reset(deferred_sel_tile.y);
            cursor_w_.reset(deferred_sel_tile.w);
            cursor_h_.reset(deferred_sel_tile.h);
            cursor_initialized_ = true;
        } else {
            cursor_x_.step(deferred_sel_tile.x, 460.0f, 30.0f, frame_dt_);
            cursor_y_.step(deferred_sel_tile.y, 460.0f, 30.0f, frame_dt_);
            cursor_w_.step(deferred_sel_tile.w, 460.0f, 30.0f, frame_dt_);
            cursor_h_.step(deferred_sel_tile.h, 460.0f, 30.0f, frame_dt_);
        }
        Color cur_col = is_picked ? pal.warning : pal.cursor_glow;
        draw_cocoon_cursor({cursor_x_.value, cursor_y_.value, cursor_w_.value, cursor_h_.value},
                           std::clamp(cursor_w_.value * 0.21f, 10.0f, 24.0f), cur_col, settings_.cursor_style);
    }

    if (total_pages > 1) {
        float dot_y = area.y + area.h - 10.0f;
        float total_w = total_pages * 18.0f;
        float start_x = area.x + (area.w - total_w) * 0.5f;
        for (int p = 0; p < total_pages; ++p) {
            bool active = (p == cur_page);
            renderer_.draw_rect({start_x + p * 18.0f, dot_y, active ? 16.0f : 7.0f, 7.0f},
                                active ? pal.accent_start : pal.text_secondary.with_alpha(0.35f), 3.5f);
        }
    }
}

void LauncherApp::render_one_row_standard_or_carousel(const ThemePalette& pal, Rect area, bool carousel) {
    const int n = static_cast<int>(active_items_.size());
    const float base_sz = carousel ? 154.0f : 144.0f;
    const float spacing = base_sz + 24.0f;

    scroll_offset_ = damp(scroll_offset_, static_cast<float>(session_.selected_index), 14.0f, frame_dt_);
    float center_x = area.x + area.w * 0.5f;
    float center_y = area.y + area.h * 0.48f;

    renderer_.push_clip(area);
    for (int i = 0; i < n; ++i) {
        float rel = static_cast<float>(i) - scroll_offset_;
        if (std::abs(rel) > 4.2f) continue;
        float dist = std::abs(rel);
        float scale = carousel ? std::max(0.74f, 1.18f - dist * 0.24f)
                               : (i == session_.selected_index ? 1.10f : 0.92f);
        float sz = base_sz * scale;
        float x = center_x + rel * spacing - sz * 0.5f;
        float y = center_y - sz * 0.5f + (carousel ? dist * 12.0f : 0.0f);

        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        const auto& item = active_items_[static_cast<size_t>(i)];
        Rect tile{x, y, sz, sz};
        last_tile_rects_.push_back({tile, i});
        draw_cocoon_tile(tile, item, pal, is_sel, false);
        renderer_.draw_text(x + sz * 0.5f, y + sz + 12.0f, item.title.substr(0, 16), 13.0f,
                            is_sel ? pal.text_primary : pal.text_secondary, TextAlign::Center, is_sel);
    }
    renderer_.pop_clip();
}

void LauncherApp::render_one_row_coverflow(const ThemePalette& pal, Rect area) {
    const int n = static_cast<int>(active_items_.size());
    scroll_offset_ = damp(scroll_offset_, static_cast<float>(session_.selected_index), 14.0f, frame_dt_);

    float cx = area.x + area.w * 0.5f;
    float cy = area.y + area.h * 0.48f;
    float card_sz = std::min(area.h - 76.0f, 206.0f);

    std::vector<int> order;
    for (int i = 0; i < n; ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        return std::abs(a - scroll_offset_) > std::abs(b - scroll_offset_);
    });

    renderer_.push_clip(area);
    for (int i : order) {
        float rel = static_cast<float>(i) - scroll_offset_;
        if (std::abs(rel) > 4.2f) continue;
        float dist = std::abs(rel);
        float side = (rel < 0.0f) ? -1.0f : (rel > 0.0f ? 1.0f : 0.0f);
        float tilt = std::min(1.0f, dist) * 0.30f;

        float x_center = cx + rel * 138.0f + side * 28.0f;
        float w = card_sz * (1.0f - tilt * 0.52f);
        float h = card_sz * std::max(0.76f, 1.0f - dist * 0.09f);
        float pinch = tilt * 24.0f;

        const auto& item = active_items_[static_cast<size_t>(i)];
        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        Rect flat_r{x_center - w * 0.5f, cy - h * 0.5f, w, h};
        last_tile_rects_.push_back({flat_r, i});

        if (std::abs(rel) <= 0.05f) {
            draw_cocoon_tile(flat_r, item, pal, is_sel, false);
        } else {
            Vec2 pts[4];
            if (rel < -0.05f) {
                pts[0] = {x_center - w * 0.5f, cy - h * 0.5f};
                pts[1] = {x_center + w * 0.5f, cy - h * 0.5f + pinch};
                pts[2] = {x_center + w * 0.5f, cy + h * 0.5f - pinch};
                pts[3] = {x_center - w * 0.5f, cy + h * 0.5f};
            } else {
                pts[0] = {x_center - w * 0.5f, cy - h * 0.5f + pinch};
                pts[1] = {x_center + w * 0.5f, cy - h * 0.5f};
                pts[2] = {x_center + w * 0.5f, cy + h * 0.5f};
                pts[3] = {x_center - w * 0.5f, cy + h * 0.5f - pinch};
            }
            float shade = std::max(0.58f, 1.0f - dist * 0.16f);
            if (item.is_folder) {
                auto folder = get_folder_texture(item);
                renderer_.draw_quad_perspective(pts, folder ? folder : get_ui_texture("iisu_no_folder_icon"),
                                                {shade, shade, shade, 1});
            } else {
                renderer_.draw_quad_perspective(pts, cover_or_icon(item), {shade, shade, shade, 1.0f});
            }
        }
    }
    renderer_.pop_clip();
}

void LauncherApp::render_one_row_docket(const ThemePalette& pal, Rect area) {
    // 100% Faithful Cocoon 3.12 Docket (XMB) Layout:
    // Top row: horizontal candy tabbed folders & tiles
    // Lower-left: vertical stack of 1:1 square white-framed game tiles
    // Lower-right: crisp floating white/glass description card with accent title + stat pills!
    const int n = static_cast<int>(active_items_.size());
    scroll_offset_ = damp(scroll_offset_, static_cast<float>(session_.selected_index), 14.0f, frame_dt_);

    const float row_y = area.y + 8.0f;
    const float tile_sz = 84.0f;
    const float spacing = 104.0f;
    const float anchor_x = area.x + 56.0f;

    renderer_.push_clip(area);
    for (int i = 0; i < n; ++i) {
        float rel = static_cast<float>(i) - scroll_offset_;
        float x = anchor_x + rel * spacing - tile_sz * 0.5f;
        if (x + tile_sz < area.x - 24 || x > area.x + area.w + 24) continue;

        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        float sz = is_sel ? (tile_sz * 1.08f) : tile_sz;
        float tx = x - (sz - tile_sz) * 0.5f;
        float ty = row_y - (sz - tile_sz) * 0.25f;

        Rect tile{tx, ty, sz, sz};
        last_tile_rects_.push_back({tile, i});
        const auto& item = active_items_[static_cast<size_t>(i)];
        draw_cocoon_tile(tile, item, pal, is_sel && !session_.docket_expanded, false);
    }

    const auto& cur = active_items_[static_cast<size_t>(session_.selected_index)];
    float lower_y = row_y + tile_sz + 24.0f;
    float lower_h = std::max(180.0f, area.y + area.h - lower_y - 6.0f);

    const GameItem* info_item = &cur;
    if (cur.is_folder) {
        auto sub = library_.items_in_folder(cur.folder_id);
        const float col_sz = 80.0f;
        const float col_gap = 12.0f;
        const float col_x = anchor_x - col_sz * 0.5f;
        int visible = std::min(static_cast<int>(sub.size()), 3);
        int start = std::max(0, session_.docket_sub_index - 1);
        if (start + visible > static_cast<int>(sub.size())) {
            start = std::max(0, static_cast<int>(sub.size()) - visible);
        }

        for (int k = 0; k < visible; ++k) {
            int idx = start + k;
            const auto* g = sub[static_cast<size_t>(idx)];
            bool active = (session_.docket_expanded && idx == session_.docket_sub_index);
            if (!session_.docket_expanded && k == 0) info_item = g;
            if (active) info_item = g;

            Rect gt{col_x, lower_y + k * (col_sz + col_gap), col_sz, col_sz};
            draw_cocoon_tile(gt, *g, pal, active, false);
        }
    }

    // Floating Cocoon Info Card (matches au-3-12.png left screen!)
    float card_x = cur.is_folder ? (anchor_x + 64.0f) : (area.x + 12.0f);
    float card_w = (area.x + area.w - 12.0f) - card_x;
    Rect card{card_x, lower_y, card_w, std::min(lower_h, 266.0f)};
    draw_soft_shadow(card, 22.0f, pal);
    renderer_.draw_glass_panel(card, pal.card_bg, pal.glass_rim, 22.0f, settings_.surface_material);

    if (info_item) {
        // Title in Cocoon Accent Color (bold top-left)
        renderer_.draw_text(card.x + 24.0f, card.y + 20.0f, info_item->title, 24.0f,
                            pal.accent_start, TextAlign::Left, true);

        // Top-right stat pills (Playtime pill + Trophies pill)
        float pill_rx = card.x + card.w - 20.0f;
        if (info_item->trophies_total > 0) {
            std::string tr_txt = std::to_string(info_item->trophies_earned) + "/" + std::to_string(info_item->trophies_total);
            float tw = renderer_.measure_text(tr_txt, 12.0f, true) + 34.0f;
            Rect tp{pill_rx - tw, card.y + 20.0f, tw, 26.0f};
            renderer_.draw_rect(tp, pal.warning.with_alpha(pal.is_light ? 0.18f : 0.25f), 13.0f);
            renderer_.draw_textured_rect({tp.x + 8.0f, tp.y + 5.0f, 15.0f, 15.0f}, get_icon("trophy"), pal.warning);
            renderer_.draw_text(tp.x + 27.0f, tp.y + 6.0f, tr_txt, 12.0f, pal.text_primary, TextAlign::Left, true);
            pill_rx -= (tw + 8.0f);
        }
        if (!info_item->is_folder) {
            std::string pt_txt = format_playtime(info_item->playtime_seconds);
            float pw = renderer_.measure_text(pt_txt, 12.0f, true) + 34.0f;
            Rect pp{pill_rx - pw, card.y + 20.0f, pw, 26.0f};
            Color pt_col = Color::from_hex(0x4A8FF5);
            renderer_.draw_rect(pp, pt_col.with_alpha(pal.is_light ? 0.16f : 0.25f), 13.0f);
            renderer_.draw_textured_rect({pp.x + 8.0f, pp.y + 5.0f, 15.0f, 15.0f}, get_ui_texture("iisu_clock"), pt_col);
            renderer_.draw_text(pp.x + 27.0f, pp.y + 6.0f, pt_txt, 12.0f, pal.text_primary, TextAlign::Left, true);
        }

        // Platform icon + Platform & Player subtitle line
        renderer_.draw_textured_rect({card.x + 24.0f, card.y + 58.0f, 16.0f, 16.0f},
                                     get_icon(platform_icon_name(info_item->platform)), pal.text_secondary);
        std::string sub = std::string(platform_short_name(info_item->platform));
        if (!info_item->is_folder) {
            sub += "   |   " + std::string(launch_backend_display_name(info_item->backend));
            if (!info_item->release_year.empty()) sub += "   |   " + info_item->release_year;
        }
        renderer_.draw_text(card.x + 46.0f, card.y + 58.0f, sub, 13.0f, pal.text_secondary, TextAlign::Left, true);

        // Multi-line wrapped description
        draw_wrapped_text(card.x + 24.0f, card.y + 88.0f, card.w - 48.0f,
                          info_item->description, 14.0f, pal.text_primary, 4);

        // Bottom subtle action prompt inside card
        std::string foot = cur.is_folder && !session_.docket_expanded
            ? ("Folder: " + cur.title + " (" + cur.subtitle + ")   |   Press Down to browse titles")
            : "Confirm: Open Game Info   |   Triangle: Item Actions / Player Picker";
        renderer_.draw_text(card.x + 24.0f, card.y + card.h - 28.0f, foot, 12.0f, pal.text_secondary);
    }

    renderer_.pop_clip();
}

void LauncherApp::render_dock(const ThemePalette& pal) {
    float ent = std::clamp(home_enter_anim_, 0.0f, 1.0f);
    float ent_ease = 1.0f - (1.0f - ent) * (1.0f - ent) * (1.0f - ent);
    float enter_dy = (1.0f - ent_ease) * (settings_.dock_on_top ? -36.0f : 36.0f);
    Rect dock = dock_rect(settings_.dock_on_top);
    dock.y += enter_dy;
    last_dock_rect_ = dock;
    draw_soft_shadow(dock, 26.0f, pal);
    renderer_.draw_glass_panel(dock, pal.pill_bg, pal.glass_rim, 26.0f, settings_.surface_material);

    const auto& items = dock_items(settings_.iisu_dock);
    float slot_w = dock.w / 6.0f;
    float cy = dock.y + dock.h * 0.5f;

    if (focus_on_dock_) {
        float target_cx = dock.x + dock_index_ * slot_w + slot_w * 0.5f;
        if (!dock_hl_init_ || !startup_opts_.screenshot_path.empty()) {
            dock_hl_x_.reset(target_cx);
            dock_hl_init_ = true;
        } else {
            dock_hl_x_.step(target_cx, 480.0f, 32.0f, frame_dt_);
        }
        Color hl_col = Color::from_hex(items[dock_index_].color);
        renderer_.draw_rect({dock_hl_x_.value - 24.0f, cy - 22.0f, 48.0f, 44.0f}, hl_col.with_alpha(0.24f), 16.0f);
        renderer_.draw_rect_outline({dock_hl_x_.value - 23.0f, cy - 21.0f, 46.0f, 42.0f}, hl_col, 2.8f, 15.0f);
    } else {
        dock_hl_init_ = false;
    }

    for (int i = 0; i < 6; ++i) {
        bool sel = (focus_on_dock_ && dock_index_ == i);
        float cx = dock.x + i * slot_w + slot_w * 0.5f;
        float sc = std::clamp(dock_scales_[static_cast<size_t>(i)].value, 0.94f, 1.24f);
        float lift = std::max(0.0f, (sc - 1.0f) / 0.16f) * 3.0f;
        const auto& item = items[i];
        Color icon_col = Color::from_hex(item.color);
        TextureId pod_tex = get_ui_texture(sel && item.selected ? item.selected : item.texture);
        if (pod_tex != kInvalidTexture) {
            float psz = (item.selected ? 42.0f : 36.0f) * sc;
            Rect pr{cx - psz * 0.5f, cy - psz * 0.5f - lift, psz, psz};
            renderer_.draw_textured_rect(pr, pod_tex, {1, 1, 1, 1}, 10.0f);
        } else {
            float bsz = 36.0f * sc;
            renderer_.draw_rect({cx - bsz * 0.5f, cy - bsz * 0.5f - lift, bsz, bsz},
                                icon_col.with_alpha(pal.is_light ? 0.16f : 0.24f), 12.0f);
            float isz = 22.0f * sc;
            renderer_.draw_textured_rect({cx - isz * 0.5f, cy - isz * 0.5f - lift, isz, isz}, get_icon(item.fallback),
                                         icon_col);
        }

        if (sel) {
            float tip_y = settings_.dock_on_top ? (dock.y + dock.h + 6.0f) : (dock.y - 26.0f);
            float tw = renderer_.measure_text(item.label, 12.5f, true) + 22.0f;
            Rect tip{cx - tw * 0.5f, tip_y - 2.0f, tw, 24.0f};
            renderer_.draw_rect(tip, pal.pill_bg, 12.0f);
            renderer_.draw_text(cx, tip_y + 2.5f, item.label, 12.5f, pal.text_primary, TextAlign::Center, true);
        }
    }
}

void LauncherApp::render_corner_hints(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    float y = settings_.dock_on_top ? 13.f : (config::kScreenHeight - 59.f);
    constexpr float kH = 46.0f, kR = 23.0f, kBadge = 28.0f, kTxt = 13.0f;
    auto badge = [&](float bx, float by, const char* tex, const char* fallback) -> float {
        TextureId id = tex ? get_ui_texture(tex) : kInvalidTexture;
        if (id != kInvalidTexture) {
            renderer_.draw_rect({bx, by, kBadge, kBadge}, Color::from_hex(0x1C1F27, 0.92f), kBadge * 0.5f);
            renderer_.draw_textured_rect({bx + 3, by + 3, kBadge - 6, kBadge - 6}, id, {1, 1, 1, 1});
            return kBadge;
        }
        float bw = std::max(kBadge, renderer_.measure_text(fallback, 12.0f, true) + 16.0f);
        renderer_.draw_rect({bx, by, bw, kBadge}, Color::from_hex(0x1C1F27, 0.92f), kBadge * 0.5f);
        renderer_.draw_text(bx + bw * 0.5f, by + 7.5f, fallback, 12.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
        return bw;
    };
    struct Hint { const char* tex; const char* fb; const char* txt; };
    auto pill = [&](float x, bool right_align, std::initializer_list<Hint> hints) {
        float w = 14.0f;
        for (const auto& h : hints) {
            float bw = h.tex ? kBadge : std::max(kBadge, renderer_.measure_text(h.fb, 12.0f, true) + 16.0f);
            w += bw + 6.0f + renderer_.measure_text(h.txt, kTxt, true) + 9.0f;
        }
        w -= 2.0f;
        Rect p{right_align ? x - w : x, y, w, kH};
        draw_soft_shadow(p, kR, pal);
        renderer_.draw_glass_panel(p, pal.pill_bg, pal.glass_rim, kR, settings_.surface_material);
        float bx = p.x + 8.0f;
        for (const auto& h : hints) {
            float bw = badge(bx, p.y + (kH - kBadge) * 0.5f, h.tex, h.fb);
            renderer_.draw_text(bx + bw + 6.0f, p.y + 14.0f, h.txt, kTxt, pal.text_primary, TextAlign::Left, true);
            bx += bw + 6.0f + renderer_.measure_text(h.txt, kTxt, true) + 9.0f;
        }
    };
    // Face buttons keep Vita symbols (iiSU glyph art is A/B/X/Y which would mislabel Vita buttons).
    const char* ok_t = tel.enter_is_circle ? "O" : "X";
    const char* bk_t = tel.enter_is_circle ? "X" : "O";
    pill(14.0f, false, {{nullptr, ok_t, "Open"}, {nullptr, bk_t, "Back"}, {nullptr, "Sq", "Info"}});
    pill(config::kScreenWidth - 14.0f, true, {{"iisu_lb", "L", "Zoom"}, {nullptr, "Tr", "Edit"}, {nullptr, "Start", "Menu"}});
}

void LauncherApp::render_game_info_overlay(const ThemePalette& pal) {
    const auto* sel = closing_ == AppOverlay::GameInfo && detail_index_ >= 0 &&
                      detail_index_ < static_cast<int>(library_.games.size())
                    ? &library_.games[detail_index_] : selected_item();
    if (!sel) return;

    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);

    Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    renderer_.draw_rect(full, Color::from_hex(0x11151E, ease));

    if (!game_info_tabs_open_) {
        // 100% Faithful Cocoon 3.12 Single-Screen Game Info with smooth slide-up action sheet!
        float sheet_slide = (1.0f - ease) * 140.0f;
        Rect hero_rect{0, 0, static_cast<float>(config::kScreenWidth), 366.0f};
        renderer_.draw_textured_rect(hero_rect, get_texture(sel->hero_path), {1, 1, 1, ease});
        renderer_.draw_gradient_rect({0, 230, 960, 140}, Color{0.07f, 0.09f, 0.13f, 0.0f},
                                     Color{0.07f, 0.09f, 0.13f, ease});

        // Lower 36%: Sleek dark Cocoon action sheet sliding cleanly up
        Rect sheet{0, 356.0f + sheet_slide, 960, 188};
        renderer_.draw_rect(sheet, Color::from_hex(0x121620, 0.98f * ease));

        renderer_.draw_textured_rect(sheet, get_ui_texture("iisu_detail_dark"), {1,1,1,.65f * ease});

        // Top action row: Back pill + Game Title (left) | Cocoon Mint Launch pill (right)
        Rect back_pill{28, 370.0f + sheet_slide, 56, 34};
        renderer_.draw_rect(back_pill, Color{1, 1, 1, 0.12f * ease}, 17.0f);
        renderer_.draw_textured_rect({back_pill.x + 19, back_pill.y + 9, 16, 16}, get_ui_texture("iisu_back"), Color{1, 1, 1, 0.92f * ease});

        renderer_.draw_text(98, 371.0f + sheet_slide, fit_label(sel->title, 640, 25), 25.0f, Color{1, 1, 1, ease}, TextAlign::Left, true);

        Rect play_btn{760, 368.0f + sheet_slide, 172, 38};
        renderer_.draw_rect(play_btn, Color::from_hex(0x2AD89A, ease), 19.0f);
        renderer_.draw_rect({play_btn.x + 8, play_btn.y + 8, 22, 22}, Color{1, 1, 1, 0.25f * ease}, 11.0f);
        renderer_.draw_text(play_btn.x + 19, play_btn.y + 11.5f, platform_.telemetry().enter_is_circle ? "O" : "X", 12.0f, Color{1, 1, 1, ease}, TextAlign::Center, true);
        renderer_.draw_text(play_btn.x + 88, play_btn.y + 9.5f, "Play", 15.5f, Color{1, 1, 1, ease}, TextAlign::Center, true);
        renderer_.draw_textured_rect({play_btn.x + play_btn.w - 30, play_btn.y + 11, 16, 16},
                                     get_ui_texture("iisu_play"), Color{1, 1, 1, ease});

        // Stat pills row (left) + 4 Cocoon circular tab buttons (right)
        float sx = 28.0f;
        float sy = 420.0f + sheet_slide;
        if (sel->trophies_total > 0) {
            std::string tr_txt = std::to_string(sel->trophies_earned) + "/" + std::to_string(sel->trophies_total);
            float tw = renderer_.measure_text(tr_txt, 13.0f, true) + 40.0f;
            renderer_.draw_rect({sx, sy, tw, 30}, Color::from_hex(0xFF943D, 0.26f * ease), 15.0f);
            renderer_.draw_textured_rect({sx + 10, sy + 7, 16, 16}, get_icon("trophy"), Color::from_hex(0xFFAE52, ease));
            renderer_.draw_text(sx + 30, sy + 6.5f, tr_txt, 13.0f, Color::from_hex(0xFFD199, ease), TextAlign::Left, true);
            sx += tw + 10.0f;
        }
        {
            std::string pt = format_playtime(sel->playtime_seconds);
            float pw = renderer_.measure_text(pt, 13.0f, true) + 40.0f;
            renderer_.draw_rect({sx, sy, pw, 30}, Color::from_hex(0x4A8FF5, 0.26f * ease), 15.0f);
            renderer_.draw_textured_rect({sx + 10, sy + 7, 16, 16}, get_ui_texture("iisu_clock"), Color::from_hex(0x7AB6FF, ease));
            renderer_.draw_text(sx + 30, sy + 6.5f, pt, 13.0f, Color::from_hex(0xCBE3FF, ease), TextAlign::Left, true);
            sx += pw + 10.0f;
        }
        {
            std::string pl = std::string(platform_short_name(sel->platform)) + "  |  " +
                             launch_backend_display_name(sel->backend);
            float pw = renderer_.measure_text(pl, 12.5f, true) + 28.0f;
            renderer_.draw_rect({sx, sy, pw, 30}, Color{1, 1, 1, 0.10f * ease}, 15.0f);
            renderer_.draw_text(sx + 14, sy + 7.5f, pl, 12.5f, Color{0.84f, 0.88f, 0.96f, ease}, TextAlign::Left, true);
        }

        // 4 Cocoon Tab Icon Circles on the right
        static constexpr const char* kTabIcons[4] = {"info", "picnic", "trophy", "logpod"};
        float tx = 744.0f;
        for (int t_i = 0; t_i < 4; ++t_i) {
            Rect tb{tx + t_i * 48.0f, sy - 3.0f, 38.0f, 36.0f};
            renderer_.draw_rect(tb, Color{1, 1, 1, 0.11f * ease}, 18.0f);
            renderer_.draw_textured_rect({tb.x + 10, tb.y + 9, 18, 18}, get_icon(kTabIcons[t_i]), Color{0.86f, 0.90f, 0.96f, ease});
        }

        draw_wrapped_text(28, 466.0f + sheet_slide, 904, sel->description, 14.0f, Color{0.82f, 0.86f, 0.94f, ease}, 2);
        renderer_.draw_text(28, 514.0f + sheet_slide, "Confirm: Launch   |   Square / Left-Right: Open 4-Tab Info Drawer   |   Cancel: Back",
                            12.0f, Color{0.60f, 0.66f, 0.76f, ease});
        return;
    }

    // Expanded 4-Tab Game Info Modal
    renderer_.draw_textured_rect(full, get_texture(sel->hero_path), {1, 1, 1, 0.42f * ease});
    renderer_.draw_rect(full, Color{0.05f, 0.07f, 0.11f, 0.65f * ease});

    float slide_y = (1.0f - ease) * 24.0f;
    Rect modal{44, 48.0f + slide_y, 872, 448};
    draw_soft_shadow(modal, 24.0f, pal);
    draw_iisu_panel(modal, pal);

    static constexpr const char* kTabs[4] = {"Game Info", "Media", "Achievements", "Activity Log"};
    float tab_w = 192.0f;
    float tab_pos = std::clamp(info_tab_slide_.value, 0.f, 3.f);
    for (int i = 0; i < 4; ++i)
        renderer_.draw_rect({modal.x+24+i*(tab_w+10), modal.y+20, tab_w, 36}, pal.tile_bg, 18);
    renderer_.draw_rect({modal.x+24+tab_pos*(tab_w+10), modal.y+20, tab_w, 36}, pal.accent_start, 18);
    for (int t_i = 0; t_i < 4; ++t_i) {
        bool active = std::abs(t_i - tab_pos) < .5f;
        Rect tr{modal.x + 24.0f + t_i * (tab_w + 10.0f), modal.y + 20.0f, tab_w, 36.0f};
        renderer_.draw_text(tr.x + tr.w * 0.5f, tr.y + 9.5f, kTabs[t_i], 14.0f,
                            active ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Center, true);
    }

    Rect body{modal.x + 24, modal.y + 74, modal.w - 48, modal.h - 120};
    if (game_info_tab_ == 0) {
        draw_cocoon_tile({body.x, body.y, 160, 160}, *sel, pal, false, false);
        renderer_.draw_text(body.x + 184, body.y + 6, fit_label(sel->title, body.w - 184, 26.5f), 26.5f, pal.accent_start, TextAlign::Left, true);
        renderer_.draw_text(body.x + 184, body.y + 44, "Platform: " + std::string(platform_short_name(sel->platform)) +
                            "   |   Player: " + launch_backend_display_name(sel->backend) +
                            "   |   Title ID: " + (sel->title_id.empty() ? "N/A" : sel->title_id), 14.0f, pal.text_secondary);
        renderer_.draw_text(body.x + 184, body.y + 72, "Genre: " + (sel->genre.empty() ? "Unknown" : sel->genre) +
                            "   |   Release: " + (sel->release_year.empty() ? "N/A" : sel->release_year), 14.0f, pal.text_secondary);
        draw_wrapped_text(body.x + 184, body.y + 104, body.w - 190.0f, sel->description, 14.5f, pal.text_primary, 4);
        if (!sel->rom_path.empty()) {
            renderer_.draw_text(body.x + 184, body.y + 196, "Path: " + sel->rom_path.substr(0, 72), 12.5f, pal.text_secondary);
        }
    } else if (game_info_tab_ == 1) {
        renderer_.draw_text(body.x, body.y, "Screenshots & Media", 16.5f, pal.text_primary, TextAlign::Left, true);
        const std::string* paths[] = {&sel->screenshot_path, &sel->hero_path, &sel->logo_path};
        const char* labels[] = {"Screenshot", "Banner", "Logo"};
        for (int i = 0; i < 3; ++i) {
            Rect shot{body.x + i * 276.0f, body.y + 38.0f, 260.0f, 152.0f};
            draw_soft_shadow(shot, 14.0f, pal);
            auto stack = get_ui_texture(pal.is_light ? "iisu_stack_light" : "iisu_stack_dark");
            renderer_.draw_textured_rect(shot, stack, {1,1,1,1}, 14);
            TextureId art = paths[i]->empty() ? kInvalidTexture : get_texture(*paths[i]);
            if (art) renderer_.draw_textured_rect({shot.x+7,shot.y+7,246,138}, art, {1,1,1,1}, 12);
            else renderer_.draw_textured_rect({shot.x+110,shot.y+42,40,40}, get_ui_texture("iisu_camera"), pal.text_secondary);
            renderer_.draw_rect({shot.x+10,shot.y+112,240,30}, {0,0,0,.62f}, 12);
            renderer_.draw_text(shot.x+130, shot.y+119, art ? labels[i] : std::string("No ") + labels[i],
                                13, {1,1,1,1}, TextAlign::Center, true);
        }
    } else if (game_info_tab_ == 2) {
        refresh_selected_trophies();
        const auto& ts = cached_trophies_;
        renderer_.draw_text(body.x, body.y,
                            "PS Vita Trophies" + (ts.npcommid.empty() ? "" : (" (" + ts.npcommid + ")")),
                            16.5f, pal.text_primary, TextAlign::Left, true);
        std::string grade_line =
            "Plat " + std::to_string(ts.have_grade[0]) + "/" + std::to_string(ts.total_grade[0]) +
            "   Gold " + std::to_string(ts.have_grade[1]) + "/" + std::to_string(ts.total_grade[1]) +
            "   Silver " + std::to_string(ts.have_grade[2]) + "/" + std::to_string(ts.total_grade[2]) +
            "   Bronze " + std::to_string(ts.have_grade[3]) + "/" + std::to_string(ts.total_grade[3]) +
            "   (" + std::to_string(ts.progress_percent) + "%)";
        renderer_.draw_text(body.x, body.y + 26, grade_line, 13.5f, pal.text_secondary);

        Rect bar_bg{body.x, body.y + 50, body.w, 12};
        renderer_.draw_rect(bar_bg, pal.tile_bg, 6.0f);
        renderer_.draw_rect({bar_bg.x, bar_bg.y, bar_bg.w * (ts.progress_percent / 100.0f), bar_bg.h},
                            pal.accent_start, 6.0f);

        if (ts.entries.empty()) {
            renderer_.draw_text(body.x, body.y + 84, "No Trophy set registered for this title.", 14.5f, pal.text_secondary);
        } else {
            int max_rows = std::min<int>(5, static_cast<int>(ts.entries.size()));
            for (int r = 0; r < max_rows; ++r) {
                const auto& tr = ts.entries[static_cast<size_t>(r)];
                Rect row{body.x, body.y + 74 + r * 44.0f, body.w, 38.0f};
                renderer_.draw_rect(row, tr.unlocked ? pal.tile_bg : pal.tile_bg.with_alpha(0.55f), 12.0f);
                Rect pill{row.x + 8, row.y + 8, 54, 22};
                renderer_.draw_rect(pill, tr.unlocked ? grade_color(tr.grade) : pal.text_secondary.with_alpha(0.35f), 11.0f);
                renderer_.draw_text(pill.x + 27, pill.y + 4, trophy_grade_name(tr.grade), 11.5f,
                                    Color{0.08f, 0.10f, 0.16f, 1.0f}, TextAlign::Center, true);
                std::string tname = (tr.hidden && !tr.unlocked) ? "Hidden Trophy" : tr.title;
                std::string tdesc = (tr.hidden && !tr.unlocked) ? "Keep playing to reveal." : tr.description;
                renderer_.draw_text(row.x + 74, row.y + 5, tname, 13.5f,
                                    tr.unlocked ? pal.text_primary : pal.text_secondary, TextAlign::Left, tr.unlocked);
                renderer_.draw_text(row.x + 74, row.y + 21, tdesc.substr(0, 68), 11.5f, pal.text_secondary);
                renderer_.draw_text(row.x + row.w - 12, row.y + 11,
                                    tr.unlocked ? (tr.unlock_date.empty() ? "Unlocked" : tr.unlock_date) : "Locked",
                                    12.0f, tr.unlocked ? pal.success : pal.text_secondary, TextAlign::Right, tr.unlocked);
            }
        }
    } else {
        renderer_.draw_text(body.x, body.y, fit_label(sel->title, body.w, 20), 20, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(body.x, body.y + 42, "Total playtime   " + format_playtime(sel->playtime_seconds),
                            16, pal.accent_start, TextAlign::Left, true);
        std::string last = "No recorded launch yet";
        if (auto it = user_meta_.last_played_epoch.find(sel->id); it != user_meta_.last_played_epoch.end()) {
            std::time_t when = static_cast<std::time_t>(it->second);
            char date[32]{};
            if (auto* dt = std::localtime(&when); dt && std::strftime(date, sizeof date, "%Y-%m-%d  %H:%M", dt))
                last = date;
        }
        renderer_.draw_text(body.x, body.y + 82, "Last launched   " + last, 16, pal.text_secondary, TextAlign::Left, true);
    }

    renderer_.draw_text(modal.x + 24, modal.y + modal.h - 30,
                        "Confirm: Launch   |   L/R or Left/Right: Switch Tabs   |   Cancel: Back",
                        12.5f, pal.text_secondary);
}

void LauncherApp::render_start_menu(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.30f : 0.52f) * ease});
    Rect panel{246, 30.0f + slide_y, 468, 484};
    draw_soft_shadow(panel, 24.0f, pal);
    draw_iisu_panel(panel, pal);

    renderer_.draw_textured_rect({panel.x + 22.0f, panel.y + 16.0f, 22.0f, 22.0f},
                                 get_ui_texture("iisu_flat_apps"), {1,1,1,1});
    renderer_.draw_text(panel.x + 52.0f, panel.y + 15.0f, std::string(config::kDisplayName) + " Menu",
                        19.5f, pal.text_primary, TextAlign::Left, true);

    struct MItem { const char* icon; std::string label; Color ic_col; };
    std::vector<MItem> opts = {
        {"search",     "Search Library",                                Color::from_hex(0x4A98FF)},
        {"scrape",     "Scrape Art & Banners (IGDB + LaunchBox)",       pal.accent_start},
        {"silk_store", "Silk Pod (Themes & Asset Packs)",               Color::from_hex(0xFF8A34)},
        {"sort",       std::string("Sort Order: ") + sort_mode_name(sort_mode_), Color::from_hex(0x7E74FF)},
        {"add",        "New Custom Folder",                             Color::from_hex(0x22C993)},
        {"edit",       edit_grid_mode_ ? "Exit Edit Grid Mode" : "Edit Grid (Move / Reflow)", Color::from_hex(0xFF9F43)},
        {"palette",    "Manage Home Presets",                           Color::from_hex(0xFF6B8B)},
        {"logpod",     "Log Pod (Playtime Analytics)",                  Color::from_hex(0x4A98FF)},
        {"picnic",     "Picnic Pod (Screenshot Gallery)",               Color::from_hex(0xFF6B8B)},
        {"settings",   "Settings",                                      pal.accent_start},
        {"refresh",    "Rescan Library",                                Color::from_hex(0x52617A)},
    };

    const float row_y0 = panel.y + 52.0f;
    const float row_step = 37.5f;
    const float row_h = 33.0f;

    // Subtle hairline dividers between rows inside the grouped Cocoon card
    for (int i = 1; i < static_cast<int>(opts.size()); ++i) {
        renderer_.draw_rect({panel.x + 26.0f, row_y0 + i * row_step - 2.5f, panel.w - 52.0f, 1.0f},
                            pal.is_light ? Color{0.85f, 0.88f, 0.92f, 0.80f} : Color{1, 1, 1, 0.08f});
    }

    float hl_y = smooth_menu_highlight(row_y0 + menu_cursor_ * row_step);
    Color sel_col = (menu_cursor_ == 2) ? Color::from_hex(0xFF8A34) : pal.accent_start;
    draw_cocoon_row_selection({panel.x + 16.0f, hl_y, panel.w - 32.0f, row_h}, sel_col, pal, 13.0f);

    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 16.0f, row_y0 + i * row_step, panel.w - 32.0f, row_h};
        renderer_.draw_textured_rect({r.x + 14.0f, r.y + 7.5f, 18.0f, 18.0f},
                                     get_icon(opts[static_cast<size_t>(i)].icon),
                                     sel ? sel_col : opts[static_cast<size_t>(i)].ic_col);
        renderer_.draw_text(r.x + 42.0f, r.y + 7.5f, opts[static_cast<size_t>(i)].label, 13.8f,
                            pal.text_primary, TextAlign::Left, true);
    }
}

void LauncherApp::render_item_menu(const ThemePalette& pal) {
    const auto* item = selected_item();
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.30f : 0.52f) * ease});
    Rect panel{254, 84.0f + slide_y, 452, 376};
    draw_soft_shadow(panel, 24.0f, pal);
    draw_iisu_panel(panel, pal);

    if (item && !item->is_folder) {
        renderer_.draw_textured_rect({panel.x + 20.0f, panel.y + 14.0f, 28.0f, 28.0f},
                                     cover_or_icon(*item), {1, 1, 1, 1}, 7.0f);
        renderer_.draw_text(panel.x + 56.0f, panel.y + 17.0f, fit_label(item->title, panel.w-78, 17.5f),
                            17.5f, pal.text_primary, TextAlign::Left, true);
    } else {
        renderer_.draw_textured_rect({panel.x + 20.0f, panel.y + 16.0f, 22.0f, 22.0f},
                                     get_ui_texture("iisu_scraper_folder"), {1,1,1,1});
        renderer_.draw_text(panel.x + 50.0f, panel.y + 16.0f, item ? item->title : "Item Actions",
                            18.0f, pal.text_primary, TextAlign::Left, true);
    }

    std::string player_row = "Change Player";
    if (item && !item->is_folder) {
        player_row += " (" + std::string(launch_backend_display_name(item->backend)) + ")";
    }
    struct IOpt { const char* icon; std::string label; Color col; };
    std::vector<IOpt> opts = {
        {"playcircle", "Launch Now",                                    pal.accent_start},
        {"info",       "Show Game Info & Trophies",                     Color::from_hex(0x4A98FF)},
        {"scrape",     "Scrape Art & Banner (IGDB / LaunchBox)",        Color::from_hex(0xFF8A34)},
        {"emulator",   player_row,                                      Color::from_hex(0x7E74FF)},
        {"star",       (item && item->favorite) ? "Remove from Favorites" : "Add to Favorites", Color::from_hex(0xF5B53B)},
        {"sub_folder", "Add to Custom Folder",                          Color::from_hex(0x22C993)},
        {"cursor_pickup", "Move Tile (Edit Grid)",                      pal.text_secondary},
    };

    const float row_y0 = panel.y + 56.0f;
    const float row_step = 42.5f;
    const float row_h = 37.0f;
    for (int i = 1; i < static_cast<int>(opts.size()); ++i) {
        renderer_.draw_rect({panel.x + 26.0f, row_y0 + i * row_step - 2.5f, panel.w - 52.0f, 1.0f},
                            pal.is_light ? Color{0.85f, 0.88f, 0.92f, 0.80f} : Color{1, 1, 1, 0.08f});
    }

    float hl_y = smooth_menu_highlight(row_y0 + menu_cursor_ * row_step);
    draw_cocoon_row_selection({panel.x + 16.0f, hl_y, panel.w - 32.0f, row_h}, pal.accent_start, pal, 13.0f);

    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 16.0f, row_y0 + i * row_step, panel.w - 32.0f, row_h};
        renderer_.draw_textured_rect({r.x + 14.0f, r.y + 9.0f, 19.0f, 19.0f},
                                     get_icon(opts[static_cast<size_t>(i)].icon),
                                     sel ? pal.accent_start : opts[static_cast<size_t>(i)].col);
        renderer_.draw_text(r.x + 44.0f, r.y + 9.5f, opts[static_cast<size_t>(i)].label, 14.2f,
                            pal.text_primary, TextAlign::Left, true);
    }
}

void LauncherApp::render_settings_overlay(const ThemePalette& pal) {
    // 100% Faithful Full-Screen Cocoon Settings matching settingsss2.png!
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    // Soft Cocoon full-screen backdrop + subtle ripped settingshero.png accent wash
    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    renderer_.draw_rect(full, pal.is_light ? Color::from_hex(0xEDF0F5, 0.98f) : Color::from_hex(0x131823, 0.99f));
    TextureId sbg = get_ui_texture("settings_bg");
    if (sbg != kInvalidTexture) {
        renderer_.draw_textured_rect(full, sbg, Color{1, 1, 1, pal.is_light ? 0.11f : 0.07f});
    }

    renderer_.draw_textured_rect({0,0,960,260}, get_ui_texture(pal.is_light ? "iisu_platforms_light" : "iisu_platforms_dark"), {1,1,1,.76f});
    draw_cocoon_screen_header(pal, std::string(config::kDisplayName) + " Settings",
                              "back", renderer_.backend_name(), "settings");

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    std::string custom_theme_label = (active_custom_theme_idx_ >= 0 &&
                                      active_custom_theme_idx_ < static_cast<int>(custom_themes_.size()))
        ? custom_themes_[static_cast<size_t>(active_custom_theme_idx_)].name
        : ("Built-in (" + std::to_string(custom_themes_.size()) + " installed)");

    auto scrape_mode = static_cast<ScrapeSourceMode>(std::clamp(settings_.scrape_source_mode, 0, 2));
    struct Row { const char* icon; std::string label; std::string value; bool is_slider; float slider_frac; };
    std::vector<Row> rows = {
        {"sun",              "Theme Mode",                           theme_mode_name(settings_.theme_mode), false, 0.0f},
        {"palette",          "Accent Color",                         kAccentPresets[static_cast<size_t>(settings_.accent_index)].name, false, 0.0f},
        {"cursor",           "Cursor Style",                         cursor_style_name(settings_.cursor_style), false, 0.0f},
        {"theme",            "Custom / Silk Pod Theme",              custom_theme_label, false, 0.0f},
        {"surface_material", "Surface Material",                     settings_.surface_material == SurfaceMaterial::Glass ? "GLASS (Cached Blur)" : "SOLID (Performance)", false, 0.0f},
        {"rows",             "Grid Rows (Zoom)",                     std::to_string(settings_.grid_rows) + (settings_.grid_rows == 1 ? " Row" : " Rows"), true, (settings_.grid_rows - 1) / 4.0f},
        {"single_row",       "One-Row Layout Style",                 one_row_style_name(settings_.one_row_style), false, 0.0f},
        {"hero",             "Hero Banner Display",                  hero_style_name(settings_.hero_style), false, 0.0f},
        {"dock",             "Dock Position",                        settings_.dock_on_top ? "Top" : "Bottom", false, 0.0f},
        {"playcircle",       "Game Tile Press Action",               settings_.show_info_before_launch ? "Show Info First" : "Launch Directly", false, 0.0f},
        {"gamepad",          "Mock Mode (Test Library)",             settings_.mock_mode ? "ON" : "OFF", false, 0.0f},
        {"volume",           "UI Sound Effects (Cocoon + iiSU)",        settings_.sound_enabled ? "ON" : "OFF", false, 0.0f},
        {"scrape",           "Scrape Artwork & Banners Now",         "IGDB + LaunchBox ->", false, 0.0f},
        {"igdb",             "Artwork Scraper Source",               scrape_source_name(scrape_mode), false, 0.0f},
        {"launchbox",        "Sync LaunchBox Games Database",        launchbox_db_ready_ ? "Indexed (Resync ->)" : "Download DB ->", false, 0.0f},
        {"folder",           "ROM Scan Directories (RetroFlow)",     rom_scan_cfg_.adrenaline_partition + " | Edit ->", false, 0.0f},
        {"appearance",       "Blur Shader Proof-of-Concept",         "Open Demo ->", false, 0.0f},
        {"config",           "Hardware & Launch Diagnostics",        "Emulators & Plugins ->", false, 0.0f},
        {"dock",             "Dock Shortcuts",                       settings_.iisu_dock ? "iiSU" : "Cocoon Pods", false, 0.0f},
        {"grid",             "Home Widgets",                         "Arrange ->", false, 0.0f},
    };

    // Scrollable grouped Cocoon white/dark rounded card (shows 9 crisp generously spaced rows at a time!)
    Rect card{28.0f, 64.0f + slide_y, 904.0f, 434.0f};
    draw_soft_shadow(card, 22.0f, pal);
    draw_iisu_panel(card, pal, 22);

    const int total = static_cast<int>(rows.size());
    const int visible = 9;
    int start = std::clamp(settings_cursor_ - 4, 0, std::max(0, total - visible));

    const float row_y0 = card.y + 10.0f;
    const float row_step = 46.0f;
    const float row_h = 42.0f;

    for (int k = 1; k < visible; ++k) {
        renderer_.draw_rect({card.x + 22.0f, row_y0 + k * row_step - 2.0f, card.w - 44.0f, 1.0f},
                            pal.is_light ? Color{0.88f, 0.90f, 0.94f, 1.0f} : Color{1, 1, 1, 0.08f});
    }

    int sel_k = std::clamp(settings_cursor_ - start, 0, visible - 1);
    float hl_y = smooth_menu_highlight(row_y0 + sel_k * row_step);
    draw_cocoon_row_selection({card.x + 8.0f, hl_y, card.w - 16.0f, row_h}, pal.accent_start, pal, 15.0f);

    for (int k = 0; k < visible && (start + k) < total; ++k) {
        int idx = start + k;
        bool sel = (idx == settings_cursor_);
        const auto& rw = rows[static_cast<size_t>(idx)];
        Rect r{card.x + 8.0f, row_y0 + k * row_step, card.w - 16.0f, row_h};

        renderer_.draw_textured_rect({r.x + 18.0f, r.y + 11.0f, 20.0f, 20.0f},
                                     get_icon(rw.icon), sel ? pal.accent_start : pal.text_secondary);
        renderer_.draw_text(r.x + 52.0f, r.y + 11.5f, rw.label, 14.5f,
                            pal.text_primary, TextAlign::Left, true);

        if (rw.is_slider) {
            draw_cocoon_slider({r.x + r.w - 290.0f, r.y + 18.0f, 170.0f, 6.0f}, rw.slider_frac, pal.accent_start, pal);
        }
        renderer_.draw_text(r.x + r.w - 18.0f, r.y + 11.5f, rw.value, 14.0f,
                            val_accent, TextAlign::Right, true);
    }

    // Subtle scrollbar track on right edge of card
    float sb_h = card.h - 32.0f;
    float thumb_h = sb_h * (static_cast<float>(visible) / static_cast<float>(total));
    float thumb_y = card.y + 16.0f + (sb_h - thumb_h) * (static_cast<float>(start) / std::max(1, total - visible));
    renderer_.draw_rect({card.x + card.w - 6.0f, thumb_y, 3.5f, thumb_h}, pal.accent_start.with_alpha(0.65f), 2.0f);

    Color rp_col = (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled)
        ? pal.danger : pal.text_secondary;
    renderer_.draw_text(34.0f, 512.0f,
                        std::string("Auto-Return Plugin: ") + return_plugin_status_label(return_plugin_status_),
                        12.5f, rp_col, TextAlign::Left, true);
    renderer_.draw_text(926.0f, 512.0f,
                        "Up/Down: Browse (" + std::to_string(settings_cursor_ + 1) + "/" + std::to_string(total) + ")  |  Left/Right: Adjust",
                        12.5f, pal.text_secondary, TextAlign::Right, true);
}

void LauncherApp::render_app_drawer(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 40.0f;
    const Color white{1, 1, 1, ease};

    // iiSU All Apps: full-screen dotted backdrop
    Color bg = pal.is_light ? Color::from_hex(0xEEF1F6, ease) : Color::from_hex(0x12151C, ease);
    renderer_.draw_rect({0, 0, 960, 544}, bg);
    TextureId dots = get_ui_texture(pal.is_light ? "iisu_dots_light" : "iisu_dots_dark");
    if (dots != kInvalidTexture) renderer_.draw_textured_rect({0, 0, 960, 544}, dots, {1, 1, 1, ease});

    drawer_hits_.clear();
    const int total = static_cast<int>(drawer_indices_.size());
    const bool games = shelf_ == Shelf::Games;
    const bool trophies = shelf_ == Shelf::Trophies;
    const bool favorites = shelf_ == Shelf::Favorites;
    const char* heading = games ? "Games" : trophies ? "Trophies" : favorites ? "Favorites" : "All Apps";
    constexpr int kCols = 6;
    constexpr float kCardW = 132.0f, kCardH = 150.0f, kGapX = 16.0f, kGapY = 18.0f;
    const float grid_x = (960.0f - (kCols * kCardW + (kCols - 1) * kGapX)) * 0.5f;
    const float grid_top = 150.0f;

    // Smooth row scroll so the cursor row stays in view
    int cur = total > 0 ? std::clamp(drawer_cursor_, 0, total - 1) : 0;
    int row = cur / kCols;
    float target = std::max(0.0f, (row - 1) * (kCardH + kGapY));
    if (!startup_opts_.screenshot_path.empty() || t < 0.05f || std::abs(target - drawer_scroll_) > 500.f) drawer_scroll_ = target;
    else drawer_scroll_ = damp(drawer_scroll_, target, 18.f, frame_dt_);

    // Keep the animated focus ring above all cards, even when moving left.
    Rect focus{};
    int first = std::max(0, static_cast<int>(drawer_scroll_ / (kCardH + kGapY)) - 1) * kCols;
    for (int i = first; i < std::min(total, first + 5*kCols); ++i) {
        int r = i / kCols, c = i % kCols;
        float y = grid_top + r * (kCardH + kGapY) - drawer_scroll_ + slide_y;
        if (y > 544.0f || y + kCardH < 110.0f) continue;
        const auto& g = library_.games[drawer_indices_[i]];
        bool sel = (i == cur);
        float sc = sel ? 1.035f : 1.0f;
        float w = kCardW * sc, h = kCardH * sc;
        float x = grid_x + c * (kCardW + kGapX) - (w - kCardW) * 0.5f;
        float yy = y - (h - kCardH) * 0.5f;
        Rect card{x, yy, w, h};
        drawer_hits_.push_back({card, i});
        draw_soft_shadow(card, 16.0f, pal);
        renderer_.draw_rect(card, pal.is_light ? white : Color::from_hex(0x232834, ease), 16.0f);
        Rect art{x + 6, yy + 6, w - 12, w - 12};
        renderer_.draw_textured_rect(art, cover_or_icon(g), white, 12.0f);
        renderer_.draw_text(x + w * 0.5f, art.y + art.h + 6.0f, fit_label(g.title, w-10, 11.5f), 11.5f, pal.text_primary.with_alpha(ease),
                            TextAlign::Center, true);
        float bw = renderer_.measure_text(platform_short_name(g.platform), 10.5f, true) + 14.0f;
        renderer_.draw_rect({x + w - bw - 10, yy + 10, bw, 18}, Color{0, 0, 0, 0.55f * ease}, 9.0f);
        renderer_.draw_text(x + w - 10 - bw * 0.5f, yy + 12, platform_short_name(g.platform), 10.5f, white, TextAlign::Center, true);
        if (sel) focus = card;
    }
    if (focus.w > 0) draw_focus(focus, pal, 18);

    // Header band (drawn over scrolled cards) with iiSU hero collage
    Rect head{0, 0, 960, 128};
    TextureId hero = games || favorites
        ? get_ui_texture(pal.is_light ? "iisu_games_hero_light" : "iisu_games_hero_dark")
        : get_ui_texture(pal.is_light ? "iisu_apps_hero_light" : "iisu_apps_hero_dark");
    renderer_.draw_rect(head, bg);
    if (hero != kInvalidTexture) renderer_.draw_textured_rect({0, -76.0f + slide_y * 0.5f, 960, 204}, hero, white);
    renderer_.draw_gradient_rect({0, 96, 960, 40}, bg.with_alpha(0.0f), bg);
    TextureId apps_ic = get_ui_texture(games ? "iisu_rom_sel" : trophies ? "iisu_retro_sel" : "iisu_apps_sel");
    if (apps_ic != kInvalidTexture) renderer_.draw_textured_rect({28, 30, 64, 64}, apps_ic, white);
    Rect title_pill{100, 42, renderer_.measure_text(heading, 26.0f, true) + 110.0f, 42};
    renderer_.draw_rect(title_pill, Color{0, 0, 0, 0.45f * ease}, 21.0f);
    renderer_.draw_text(title_pill.x + 18, title_pill.y + 8, heading, 26.0f, white, TextAlign::Left, true);
    renderer_.draw_text(title_pill.x + title_pill.w - 18, title_pill.y + 13, std::to_string(total) + " titles", 14.0f,
                        Color{1, 1, 1, 0.8f * ease}, TextAlign::Right, true);

    if (total == 0) {
        auto empty_icon = get_ui_texture(favorites ? "iisu_no_folder_icon" :
                                         trophies ? "iisu_no_console_icon" : "iisu_no_rom_icon");
        renderer_.draw_textured_rect({436,171,88,88}, empty_icon);
        const char* message = favorites ? "Use Triangle on a game to add it to Favorites."
                                      : trophies ? "No PS Vita titles found." : "No titles found. Try Rescan Library.";
        renderer_.draw_text(480, 274, message, 18, pal.text_primary, TextAlign::Center, true);
    } else {
        const auto& g = library_.games[drawer_indices_[cur]];
        float tw = std::min(420.0f, renderer_.measure_text(g.title, 15.0f, true) + 40.0f);
        Rect sp{960 - 28 - tw, 46, tw, 34};
        renderer_.draw_rect(sp, Color{0, 0, 0, 0.45f * ease}, 17.0f);
        renderer_.draw_text(sp.x + sp.w * 0.5f, sp.y + 8, fit_label(g.title, tw-24, 15.0f), 15.0f, white, TextAlign::Center, true);
    }
}

void LauncherApp::render_presets_overlay(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.30f : 0.52f) * ease});
    Rect panel{120, 62.0f + slide_y, 720, 420};
    draw_soft_shadow(panel, 24.0f, pal);
    draw_iisu_panel(panel, pal);
    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_textured_rect({panel.x + 22.0f, panel.y + 18.0f, 22.0f, 22.0f},
                                 get_ui_texture(pal.is_light ? "iisu_layout_light" : "iisu_layout_dark"), {1,1,1,1});
    renderer_.draw_text(panel.x + 52.0f, panel.y + 17.0f, "Home Presets", 20.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 24.0f, panel.y + 22.0f, "Triangle: Save Current Setup",
                        12.5f, val_accent, TextAlign::Right, true);

    int visible = std::min<int>(6, static_cast<int>(presets_.size()));
    for (int i = 1; i < visible; ++i) {
        renderer_.draw_rect({panel.x + 26.0f, panel.y + 62.0f + i * 52.0f - 2.0f, panel.w - 52.0f, 1.0f},
                            pal.is_light ? Color{0.87f, 0.90f, 0.94f, 1.0f} : Color{1, 1, 1, 0.08f});
    }
    if (visible > 0) {
        int sel_i = std::clamp(preset_cursor_, 0, visible - 1);
        float hl_y = smooth_menu_highlight(panel.y + 62.0f + sel_i * 52.0f);
        draw_cocoon_row_selection({panel.x + 18.0f, hl_y, panel.w - 36.0f, 46.0f}, pal.accent_start, pal, 14.0f);
    }
    for (int i = 0; i < visible; ++i) {
        const auto& pr = presets_[static_cast<size_t>(i)];
        bool sel = (i == preset_cursor_);
        Rect r{panel.x + 18.0f, panel.y + 62.0f + i * 52.0f, panel.w - 36.0f, 46.0f};
        renderer_.draw_textured_rect({r.x + 14.0f, r.y + 13.0f, 20.0f, 20.0f},
                                     get_icon("theme"), sel ? pal.accent_start : pal.text_secondary);
        renderer_.draw_text(r.x + 46.0f, r.y + 6.0f, pr.name, 14.5f,
                            pal.text_primary, TextAlign::Left, true);
        std::string summary = std::string(theme_mode_name(pr.theme_mode)) + "  |  " +
                              (pr.surface_material == SurfaceMaterial::Glass ? "GLASS" : "SOLID") + "  |  " +
                              std::to_string(pr.grid_rows) + " Row" + (pr.grid_rows > 1 ? "s" : "") +
                              (pr.grid_rows == 1 ? std::string(" (") + one_row_style_name(pr.one_row_style) + ")" : "") +
                              (pr.dock_on_top ? "  |  Top Dock" : "  |  Bottom Dock");
        renderer_.draw_text(r.x + 46.0f, r.y + 25.0f, summary, 12.0f, pal.text_secondary);
    }
    renderer_.draw_text(panel.x + 24.0f, panel.y + panel.h - 28.0f,
                        "Confirm: Apply Preset   |   Triangle: Save Current   |   Cancel: Back",
                        12.0f, pal.text_secondary);
}

void LauncherApp::render_log_pod(const ThemePalette& pal) {
    // 100% Faithful Cocoon Log Pod matching logss2.png (blue tree-rings backdrop + floating stats + crisp white cards!)
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    TextureId lbg = get_ui_texture("log_bg");
    if (lbg != kInvalidTexture) {
        renderer_.draw_textured_rect(full, lbg, {1, 1, 1, 1});
    } else {
        renderer_.draw_gradient_rect(full, Color::from_hex(0x4E94FF), Color::from_hex(0x7DB3FF));
    }

    draw_iisu_backdrop(pal, "detail", 0.5f);
    draw_cocoon_screen_header(pal, "Log", "home", "Activity", "logpod", Color::from_hex(0x3B82F6));

    // Hero stat banner across top (matching logss2.png's bold white Play Time / Games Played / Total Hours!)
    Rect stats_bar{28.0f, 64.0f + slide_y, 904.0f, 84.0f};
    renderer_.draw_rect(stats_bar, Color{0.10f, 0.24f, 0.52f, 0.32f}, 20.0f);
    auto draw_stat = [&](float cx, const char* lbl, const std::string& val) {
        renderer_.draw_text(cx, stats_bar.y + 14.0f, lbl, 13.0f, Color{0.92f, 0.96f, 1.0f, 0.92f}, TextAlign::Center, true);
        renderer_.draw_text(cx, stats_bar.y + 38.0f, val, 26.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    };
    draw_stat(180.0f, "Total Playtime", format_playtime(play_seconds_));
    draw_stat(480.0f, "Titles Played", std::to_string(played_) + " / " + std::to_string(library_.games.size()));
    draw_stat(780.0f, "Sync Source", return_plugin_status_ == ReturnPluginStatus::VitaAutoLauncher ? "VAL + Live" : "Cocoon Live");

    // Top 5 played games inside crisp Cocoon white rounded card
    Rect card{28.0f, 162.0f + slide_y, 904.0f, 344.0f};
    draw_soft_shadow(card, 22.0f, pal);
    draw_iisu_panel(card, pal, 22);

    int max_sec = most_played_.empty() ? 1 : std::max(1, library_.games[most_played_[0]].playtime_seconds);
    for (int i = 0; i < static_cast<int>(most_played_.size()); ++i) {
        const auto* g = &library_.games[most_played_[i]];
        Rect row{card.x + 18.0f, card.y + 14.0f + i * 62.0f, card.w - 36.0f, 54.0f};
        if (i > 0) {
            renderer_.draw_rect({row.x + 8.0f, row.y - 4.0f, row.w - 16.0f, 1.0f},
                                pal.is_light ? Color{0.88f, 0.90f, 0.94f, 1.0f} : Color{1, 1, 1, 0.08f});
        }
        if (i == log_cursor_) renderer_.draw_rect_outline(row, pal.accent_start, 2, 12);
        renderer_.draw_textured_rect({row.x + 8.0f, row.y + 7.0f, 40.0f, 40.0f}, cover_or_icon(*g), {1, 1, 1, 1}, 9.0f);
        renderer_.draw_text(row.x + 60.0f, row.y + 6.0f, g->title, 15.0f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(row.x + row.w - 12.0f, row.y + 6.0f, format_playtime(g->playtime_seconds),
                            14.0f, Color::from_hex(0x3B82F6), TextAlign::Right, true);
        float frac = (static_cast<float>(g->playtime_seconds) / max_sec) * ease;
        Rect bar{row.x + 60.0f, row.y + 33.0f, row.w - 76.0f, 8.0f};
        renderer_.draw_rect(bar, pal.badge_bg, 4.0f);
        renderer_.draw_rect({bar.x, bar.y, std::max(8.0f, bar.w * frac), bar.h}, Color::from_hex(0x4E94FF), 4.0f);
    }
    {
        const std::string foot = "Up/Down: Choose game  |  Confirm: Activity  |  Cancel: Home";
        float fw = renderer_.measure_text(foot, 11.8f, true) + 28.0f;
        renderer_.draw_rect({28.0f, 510.0f, fw, 24.0f}, Color{1, 1, 1, 0.88f}, 12.0f);
        renderer_.draw_text(42.0f, 515.0f, foot, 11.8f, Color::from_hex(0x3B4961), TextAlign::Left, true);
    }
}

void LauncherApp::render_picnic_pod(const ThemePalette& pal) {
    // 100% Faithful Cocoon Picnic Pod matching picnicss2.png (coral-pink backdrop + white-framed photo showcase!)
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    TextureId pbg = get_ui_texture("picnic_bg");
    if (pbg != kInvalidTexture) {
        renderer_.draw_textured_rect(full, pbg, {1, 1, 1, 1});
    } else {
        renderer_.draw_gradient_rect(full, Color::from_hex(0xF698AA), Color::from_hex(0xE86C84));
    }

    draw_iisu_backdrop(pal, "detail", 0.38f);
    draw_cocoon_screen_header(pal, "Picnic", "home",
                              std::to_string(picnic_shots_.size()) + " Captures",
                              "picnic", Color::from_hex(0xF05D7B));

    int count = static_cast<int>(picnic_shots_.size());
    if (count == 0) {
        Rect empty_c{240, 210, 480, 120};
        renderer_.draw_rect(empty_c, Color{1, 1, 1, 0.94f}, 22.0f);
        renderer_.draw_textured_rect({461,226,38,38}, get_ui_texture("iisu_camera"), Color::from_hex(0x465269));
        renderer_.draw_text(480, 278, "No Vita screenshots found in ux0:picture/SCREENSHOT/",
                            14.5f, Color::from_hex(0x252D3D), TextAlign::Center, true);
        return;
    }

    int cur = std::clamp(picnic_cursor_, 0, count - 1);
    if (photo_fullscreen_) {
        renderer_.draw_rect(full, Color{0,0,0,1});
        renderer_.draw_textured_rect(full, get_texture(picnic_shots_[cur].second));
        return;
    }
    float glide_dx = std::clamp((picnic_slide_.value - static_cast<float>(cur)) * 340.0f, -260.0f, 260.0f);

    // Peeking next cards on the right (exact picnicss2.png layered Polaroid deck look!)
    for (int offset = 2; offset >= 1; --offset) {
        if (cur + offset >= count) continue;
        Rect peek{540.0f + offset * 76.0f + glide_dx * 0.45f, 118.0f + offset * 14.0f + slide_y, 330.0f, 224.0f};
        draw_soft_shadow(peek, 18.0f, pal);
        renderer_.draw_rect(peek, Color{1, 1, 1, 0.96f}, 18.0f);
        renderer_.draw_textured_rect({peek.x + 10.0f, peek.y + 10.0f, peek.w - 20.0f, peek.h - 20.0f},
                                     get_texture(picnic_shots_[static_cast<size_t>(cur + offset)].second),
                                     {1, 1, 1, 0.92f}, 11.0f);
    }

    // Large crisp white-framed hero showcase photo card on left-center (matching picnicss2.png!)
    Rect main_frame{42.0f + glide_dx, 84.0f + slide_y, 560.0f, 344.0f};
    draw_soft_shadow(main_frame, 20.0f, pal);
    renderer_.draw_rect(main_frame, Color{1, 1, 1, 1}, 20.0f);
    renderer_.draw_textured_rect({main_frame.x + 12.0f, main_frame.y + 12.0f, main_frame.w - 24.0f, main_frame.h - 24.0f},
                                 get_texture(picnic_shots_[static_cast<size_t>(cur)].second),
                                 {1, 1, 1, 1}, 12.0f);

    // Floating white caption badge overlapping bottom edge of main photo (exact picnicss2.png!)
    Rect cap{142.0f + glide_dx * 0.55f, main_frame.y + main_frame.h - 28.0f, 360.0f, 62.0f};
    draw_soft_shadow(cap, 18.0f, pal);
    renderer_.draw_rect(cap, Color{1, 1, 1, 0.98f}, 18.0f);
    renderer_.draw_textured_rect({cap.x + 14.0f, cap.y + 13.0f, 36.0f, 36.0f},
                                 get_icon("picnic"), Color::from_hex(0xF05D7B));
    renderer_.draw_text(cap.x + 62.0f, cap.y + 12.0f,
                        picnic_shots_[static_cast<size_t>(cur)].first.substr(0, 28),
                        16.0f, Color::from_hex(0x252D3D), TextAlign::Left, true);
    renderer_.draw_text(cap.x + 62.0f, cap.y + 35.0f,
                        "Capture " + std::to_string(cur + 1) + " of " + std::to_string(count) + "  |  Left/Right to browse",
                        12.0f, Color::from_hex(0x52617A), TextAlign::Left, true);

    {
        const std::string foot = "Left/Right: Browse  |  Confirm: Fullscreen  |  Cancel: Back";
        float fw = renderer_.measure_text(foot, 11.8f, true) + 28.0f;
        renderer_.draw_rect({28.0f, 508.0f, fw, 24.0f}, Color{1, 1, 1, 0.88f}, 12.0f);
        renderer_.draw_text(42.0f, 513.0f, foot, 11.8f, Color::from_hex(0x3B4961), TextAlign::Left, true);
    }
}

void LauncherApp::render_quick_settings(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_x = (1.0f - ease) * 96.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.28f : 0.46f) * ease});
    float y = settings_.dock_on_top ? 66.0f : 42.0f;
    Rect drawer{516.0f + slide_x, y, 420.0f, 460.0f};
    draw_soft_shadow(drawer, 24.0f, pal);
    draw_iisu_panel(drawer, pal);
    renderer_.draw_textured_rect({drawer.x + 20.0f, drawer.y + 15.0f, 20.0f, 20.0f},
                                 get_icon("settings"), pal.accent_start);
    renderer_.draw_text(drawer.x + 48.0f, drawer.y + 14.0f, "Quick Settings", 18.5f, pal.text_primary, TextAlign::Left, true);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    int vol = std::clamp(platform_.get_system_volume(), 0, 30);
    struct QRow { const char* icon; std::string label; std::string val; Color val_col; bool custom_col; };
    std::vector<QRow> rows = {
        {vol == 0 ? "volume_mute" : "volume", "System Volume", std::to_string(vol) + " / 30", val_accent, false},
        {"surface_material", "Surface Material", settings_.surface_material == SurfaceMaterial::Glass ? "GLASS" : "SOLID", val_accent, false},
        {"sun",              "Theme Mode", theme_mode_name(settings_.theme_mode), val_accent, false},
        {"dock",             "Dock Position", settings_.dock_on_top ? "Top" : "Bottom", val_accent, false},
        {"volume_medium",    "UI Sound SFX", settings_.sound_enabled ? "ON" : "OFF", val_accent, false},
        {"gamepad",          "Mock Mode", settings_.mock_mode ? "ON" : "OFF", val_accent, false},
        {"theme",            "Export RTL PS Menu Theme", return_plugin_status_ == ReturnPluginStatus::ReturnToLauncher ? "Ready" : "N/A", val_accent, false},
        {"moon",             "Sleep Vita (Standby)", sleep_armed_ ? "ARMED - Confirm!" : "Confirm ->", sleep_armed_ ? pal.warning : pal.text_secondary, true},
        {"reload",           "Reboot Vita (Cold Reset)", reboot_armed_ ? "ARMED - Confirm!" : "Confirm ->", reboot_armed_ ? pal.danger : pal.text_secondary, true},
    };

    const float row_y0 = drawer.y + 48.0f;
    const float row_step = 36.0f;
    for (size_t i = 1; i < rows.size(); ++i) {
        renderer_.draw_rect({drawer.x + 22.0f, row_y0 + static_cast<float>(i) * row_step - 2.0f, drawer.w - 44.0f, 1.0f},
                            pal.is_light ? Color{0.88f, 0.90f, 0.94f, 1.0f} : Color{1, 1, 1, 0.08f});
    }

    float hl_y = smooth_menu_highlight(row_y0 + static_cast<float>(quick_cursor_) * row_step);
    Color hl_col = pal.accent_start;
    if (quick_cursor_ == 7 && sleep_armed_) hl_col = pal.warning;
    else if (quick_cursor_ == 8 && reboot_armed_) hl_col = pal.danger;
    draw_cocoon_row_selection({drawer.x + 12.0f, hl_y, drawer.w - 24.0f, 32.0f}, hl_col, pal, 12.0f);

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == quick_cursor_);
        Rect r{drawer.x + 12.0f, row_y0 + static_cast<float>(i) * row_step, drawer.w - 24.0f, 32.0f};
        renderer_.draw_textured_rect({r.x + 12.0f, r.y + 7.0f, 18.0f, 18.0f},
                                     get_icon(rows[i].icon), sel ? hl_col : pal.text_secondary);
        renderer_.draw_text(r.x + 38.0f, r.y + 7.0f, rows[i].label, 13.2f,
                            pal.text_primary, TextAlign::Left, true);
        if (i == 0) {
            draw_cocoon_slider({r.x + 186.0f, r.y + 13.0f, 124.0f, 6.0f}, static_cast<float>(vol) / 30.0f, hl_col, pal);
        }
        Color vc = rows[i].custom_col ? rows[i].val_col : val_accent;
        renderer_.draw_text(r.x + r.w - 12.0f, r.y + 7.0f, rows[i].val, 12.8f, vc, TextAlign::Right, true);
    }

    Rect runner_box{drawer.x + 14.0f, drawer.y + 378.0f, drawer.w - 28.0f, 44.0f};
    renderer_.draw_rect(runner_box, pal.tile_bg, 12.0f);
    renderer_.draw_text(runner_box.x + 12.0f, runner_box.y + 6.0f, "Detected Emulators / Runners:",
                        11.5f, pal.text_secondary, TextAlign::Left, true);
    std::string run_str = installed_runners_.empty() ? "None detected" : installed_runners_;
    if (run_str.size() > 48) run_str = run_str.substr(0, 45) + "...";
    renderer_.draw_text(runner_box.x + 12.0f, runner_box.y + 22.0f, run_str, 11.8f, pal.text_primary);

    renderer_.draw_text(drawer.x + 18.0f, drawer.y + drawer.h - 24.0f,
                        "Left/Right: Adjust   |   Select/Cancel: Close", 11.8f, pal.text_secondary);
}

void LauncherApp::render_search_overlay(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 40.0f;
    const Color white{1, 1, 1, ease};

    Color bg = pal.is_light ? Color::from_hex(0xEEF1F6, ease) : Color::from_hex(0x12151C, ease);
    renderer_.draw_rect({0, 0, 960, 544}, bg);
    TextureId dots = get_ui_texture(pal.is_light ? "iisu_dots_light" : "iisu_dots_dark");
    if (dots != kInvalidTexture) renderer_.draw_textured_rect({0, 0, 960, 544}, dots, {1, 1, 1, ease});
    Color card_col = pal.is_light ? white : Color::from_hex(0x232834, ease);
    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    const auto& matches = search_results();

    // Big rounded search bar
    Rect bar{60, 26.0f + slide_y, 840, 56};
    search_bar_ = bar;
    search_hits_.clear();
    draw_soft_shadow(bar, 28.0f, pal);
    renderer_.draw_rect(bar, card_col, 28.0f);
    TextureId s_ic = get_ui_texture("iisu_search_sel");
    if (s_ic != kInvalidTexture) renderer_.draw_textured_rect({bar.x + 8, bar.y + 4, 48, 48}, s_ic, white);
    renderer_.draw_textured_rect({bar.x+bar.w-164,bar.y+14,28,28}, get_ui_texture(search_query_.empty() ? "iisu_keyboard" : "iisu_clear"), pal.text_secondary);
    bool blink = (static_cast<int>(anim_time_ * 2.0f) % 2 == 0);
    if (search_query_.empty()) {
        renderer_.draw_text(bar.x + 68, bar.y + 17, "Search your library...  (Square: keyboard)", 17.0f,
                            pal.text_secondary.with_alpha(ease));
    } else {
        renderer_.draw_text(bar.x + 68, bar.y + 15, fit_label(search_query_ + (blink ? "_" : ""), 590, 20), 20.0f,
                            pal.text_primary.with_alpha(ease), TextAlign::Left, true);
    }
    renderer_.draw_text(bar.x + bar.w - 24, bar.y + 19,
                        std::to_string(matches.size()) + (matches.size() == 1 ? " result" : " results"), 14.0f,
                        val_accent.with_alpha(ease), TextAlign::Right, true);

    // Platform chips with LB / RB glyphs at the ends
    struct Chip { const char* label; int filter; };
    static constexpr Chip kChips[9] = {
        {"All", -1},
        {"Vita", static_cast<int>(PlatformKind::PsVita)},
        {"PSP", static_cast<int>(PlatformKind::Psp)},
        {"PS1", static_cast<int>(PlatformKind::Ps1)},
        {"NDS", static_cast<int>(PlatformKind::Nds)},
        {"3DS", static_cast<int>(PlatformKind::N3ds)},
        {"GBA", static_cast<int>(PlatformKind::Gba)},
        {"SNES", static_cast<int>(PlatformKind::Snes)},
        {"N64", static_cast<int>(PlatformKind::N64)},
    };
    float cy = 96.0f + slide_y;
    TextureId lb = get_ui_texture("iisu_lb"), rb = get_ui_texture("iisu_rb");
    if (lb != kInvalidTexture) renderer_.draw_textured_rect({60, cy - 2, 36, 36}, lb, white);
    if (rb != kInvalidTexture) renderer_.draw_textured_rect({864, cy - 2, 36, 36}, rb, white);
    float chip_w = 80.0f, chip_gap = 6.0f;
    float cx0 = 480.0f - (9 * chip_w + 8 * chip_gap) * 0.5f;
    for (int i = 0; i < 9; ++i) {
        bool active = (search_platform_filter_ == kChips[i].filter);
        Rect cr{cx0 + i * (chip_w + chip_gap), cy, chip_w, 32};
        search_chips_[i] = cr;
        renderer_.draw_rect(cr, active ? pal.accent_start.with_alpha(ease) : card_col, 16.0f);
        renderer_.draw_text(cr.x + cr.w * 0.5f, cr.y + 8, kChips[i].label, 13.5f,
                            active ? white : pal.text_secondary.with_alpha(ease), TextAlign::Center, true);
    }

    // 2-column result cards
    int total = static_cast<int>(matches.size());
    const float grid_top = 146.0f;
    constexpr float kW = 410.0f, kH = 84.0f, kGapX = 20.0f, kGapY = 14.0f;
    if (total == 0) {
        renderer_.draw_textured_rect({436,195,88,88}, get_ui_texture("iisu_no_rom_icon"));
        renderer_.draw_text(480, 300, "No matching titles. Press Triangle to clear filters.", 16.0f,
                            pal.text_secondary.with_alpha(ease), TextAlign::Center, true);
    } else {
        int cur = std::clamp(search_cursor_, 0, total - 1);
        float target = std::max(0.0f, (cur / 2 - 2) * (kH + kGapY));
        if (!startup_opts_.screenshot_path.empty() || t < 0.05f || std::abs(target - search_scroll_) > 350.f) search_scroll_ = target;
        else search_scroll_ = damp(search_scroll_, target, 18.f, frame_dt_);
        renderer_.push_clip({46, grid_top-6, 868, 366});
        Rect focus{};
        int first = std::max(0, static_cast<int>(search_scroll_ / (kH + kGapY)) - 1) * 2;
        for (int i = first; i < std::min(total, first + 14); ++i) {
            float y = grid_top + (i / 2) * (kH + kGapY) - search_scroll_ + slide_y;
            if (y > 500.0f || y + kH < grid_top - 4) continue;
            const auto* g = matches[static_cast<size_t>(i)];
            bool sel = (i == cur);
            Rect r{480.0f - kW - kGapX * 0.5f + (i % 2) * (kW + kGapX), y, kW, kH};
            search_hits_.push_back({r, i});
            draw_soft_shadow(r, 18.0f, pal);
            renderer_.draw_rect(r, card_col, 18.0f);
            renderer_.draw_textured_rect({r.x + 10, r.y + 10, 64, 64}, cover_or_icon(*g), white, 12.0f);
            renderer_.draw_text(r.x + 86, r.y + 14, fit_label(g->title, r.w-100, 16), 16.0f, pal.text_primary.with_alpha(ease), TextAlign::Left, true);
            std::string sub = std::string(platform_short_name(g->platform)) + "  |  " + launch_backend_display_name(g->backend);
            renderer_.draw_text(r.x + 86, r.y + 38, sub, 12.5f, pal.text_secondary.with_alpha(ease));
            renderer_.draw_text(r.x + r.w - 16, r.y + 58, format_playtime(g->playtime_seconds), 12.5f,
                                val_accent.with_alpha(ease), TextAlign::Right, true);
            if (sel) focus = r;
        }
        if (focus.w > 0) draw_focus(focus, pal, 20);
        renderer_.pop_clip();
    }
    // Bottom fade so cards slide under the hint bar
    renderer_.draw_gradient_rect({0, 500, 960, 44}, bg.with_alpha(0.0f), bg);
    renderer_.draw_text(480, 516, "Confirm: Launch   |   L/R: Platform   |   Square: Keyboard   |   Triangle: Clear   |   Cancel: Close",
                        13.0f, pal.text_secondary.with_alpha(ease), TextAlign::Center, true);
}

void LauncherApp::render_player_picker(const ThemePalette& pal) {
    const auto* sel = selected_item();
    if (!sel || sel->is_folder) return;

    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 24.0f;

    auto choices = available_players_for_platform(sel->platform);
    const int n_players = static_cast<int>(choices.size());
    const bool has_adr_opts = (sel->platform == PlatformKind::Psp || sel->platform == PlatformKind::Ps1);
    const int total_rows = n_players + (has_adr_opts ? 3 : 0);
    int cur = (total_rows > 0) ? std::clamp(player_cursor_, 0, total_rows - 1) : 0;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    float panel_h = has_adr_opts ? 444.0f : 340.0f;
    Rect panel{170, (config::kScreenHeight - panel_h) * 0.5f + slide_y, 620, panel_h};
    draw_soft_shadow(panel, 24.0f, pal);
    draw_iisu_panel(panel, pal);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_textured_rect({panel.x+panel.w-60, panel.y+9, 40,40}, get_ui_texture("iisu_controller"));
    renderer_.draw_text(panel.x + 24, panel.y + 18, "Select Player / Emulator Backend",
                        19.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + 24, panel.y + 44,
                        sel->title + "   (" + platform_short_name(sel->platform) + ")",
                        13.5f, val_accent, TextAlign::Left, true);

    float y = panel.y + 76.0f;
    for (int i = 0; i < n_players && i < 4; ++i) {
        const auto& c = choices[static_cast<size_t>(i)];
        bool focused = (i == cur);
        bool is_active = (c.backend == sel->backend &&
                          (c.core_name.empty() || c.core_name == sel->core_name));
        Rect r{panel.x + 22, y, panel.w - 44, 44};
        renderer_.draw_rect(r, focused ? pal.accent_start : pal.tile_bg, 12.0f);
        renderer_.draw_text(r.x + 16, r.y + 7, c.label, 14.5f,
                            focused ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        std::string meta = c.core_name.empty() ? "Direct Vita / Adrenaline launch" : ("Core: " + c.core_name);
        renderer_.draw_text(r.x + 16, r.y + 25, meta, 11.8f,
                            focused ? Color{0.92f, 0.96f, 1.0f, 1.0f} : pal.text_secondary);
        if (is_active) {
            renderer_.draw_text(r.x + r.w - 16, r.y + 14, "[ACTIVE]", 12.2f,
                                focused ? Color{1, 1, 1, 1} : pal.success, TextAlign::Right, true);
        }
        y += 50.0f;
    }

    if (has_adr_opts) {
        y += 8.0f;
        renderer_.draw_text(panel.x + 24, y, "Adrenaline Bubble Booter (320B boot.bin / BBD1)",
                            13.0f, pal.text_secondary, TextAlign::Left, true);
        y += 22.0f;

        struct AdrRow { const char* label; const char* val; };
        AdrRow arows[3] = {
            {"ISO Driver (Adrenaline v7/v8)", adrenaline_driver_name(sel->adrenaline_driver)},
            {"PSP CPU Clock Speed",           adrenaline_cpu_name(sel->adrenaline_cpu)},
            {"High Memory Layout",            adrenaline_high_mem_name(sel->adrenaline_high_mem)},
        };
        for (int k = 0; k < 3; ++k) {
            bool focused = (cur == n_players + k);
            Rect r{panel.x + 22, y + k * 38.0f, panel.w - 44, 32};
            renderer_.draw_rect(r, focused ? pal.accent_start : pal.tile_bg, 10.0f);
            renderer_.draw_text(r.x + 14, r.y + 7.5f, arows[k].label, 12.8f,
                                focused ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
            renderer_.draw_text(r.x + r.w - 14, r.y + 7.5f, arows[k].val, 12.8f,
                                focused ? Color{1, 1, 1, 1} : val_accent, TextAlign::Right, true);
        }
    }

    renderer_.draw_text(panel.x + 24, panel.y + panel.h - 26,
                        "Persisted per-game to players.ini   |   Left/Right or Confirm: Edit   |   Cancel: Back",
                        11.8f, pal.text_secondary);
}

void LauncherApp::render_scan_settings(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    renderer_.draw_rect({0, 0, 960, 544},
                        pal.is_light ? Color::from_hex(0xEDF0F5, 0.96f) : Color::from_hex(0x131823, 0.98f));
    renderer_.draw_textured_rect({0,0,960,260}, get_ui_texture(pal.is_light ? "iisu_platforms_light" : "iisu_platforms_dark"), {1,1,1,.76f});
    draw_cocoon_screen_header(pal, "ROM Scan Directories", "back", "rom_dirs.ini", "folder");

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    auto dir_label = [&](PlatformKind p, const char* fallback) -> std::string {
        auto it = rom_scan_cfg_.custom_rom_dirs.find(static_cast<int>(p));
        if (it != rom_scan_cfg_.custom_rom_dirs.end() && !it->second.empty()) return it->second;
        return std::string("Auto (") + fallback + ")";
    };

    struct SRow { const char* icon; std::string label; std::string val; };
    std::vector<SRow> rows = {
        {"psp",      "Adrenaline Partition (PSP / PS1)",              rom_scan_cfg_.adrenaline_partition + "pspemu/"},
        {"folder",   "Auto-Import RetroFlow ROMs, Covers & BGs",      rom_scan_cfg_.scan_retroflow_dirs ? "ON (ux0:data/RetroFlow/)" : "OFF"},
        {"retroarch","Scan RetroArch .lpl Playlists",                 rom_scan_cfg_.scan_retroarch_playlists ? "ON" : "OFF"},
        {"ps1",      "PS1 ROM Folder (CHD/PBP/CUE/M3U)",              dir_label(PlatformKind::Ps1, "RetroFlow + ux0:roms/ps1")},
        {"gba",      "GBA ROM Folder (GBA/ZIP/7Z)",                   dir_label(PlatformKind::Gba, "RetroFlow + ux0:roms/gba")},
        {"snes",     "SNES ROM Folder (SFC/SMC/ZIP)",                 dir_label(PlatformKind::Snes, "RetroFlow + ux0:roms/snes")},
        {"n64",      "N64 ROM Folder (DaedalusX64)",                  dir_label(PlatformKind::N64, "RetroFlow + DaedalusX64/Roms")},
        {"nds",      "NDS ROM Folder (DSVita)",                       dir_label(PlatformKind::Nds, "RetroFlow + ux0:data/dsvita")},
        {"n3ds",     "3DS ROM Folder (Azahar)",                       dir_label(PlatformKind::N3ds, "RetroFlow + ux0:data/azahar/roms")},
        {"refresh",  "Rescan Full Library Now",                       "Press Confirm ->"},
    };

    Rect card{28.0f, 64.0f + slide_y, 904.0f, 434.0f};
    draw_soft_shadow(card, 22.0f, pal);
    draw_iisu_panel(card, pal, 22);

    const float row_y0 = card.y + 12.0f;
    const float row_step = 41.0f;
    for (size_t i = 1; i < rows.size(); ++i) {
        renderer_.draw_rect({card.x + 22.0f, row_y0 + static_cast<float>(i) * row_step - 2.0f, card.w - 44.0f, 1.0f},
                            pal.is_light ? Color{0.88f, 0.90f, 0.94f, 1.0f} : Color{1, 1, 1, 0.08f});
    }
    float hl_y = smooth_menu_highlight(row_y0 + static_cast<float>(scan_cursor_) * row_step);
    Color hl_col = (scan_cursor_ == 9) ? pal.success : pal.accent_start;
    draw_cocoon_row_selection({card.x + 10.0f, hl_y, card.w - 20.0f, 36.0f}, hl_col, pal, 13.0f);

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == scan_cursor_);
        Rect r{card.x + 10.0f, row_y0 + static_cast<float>(i) * row_step, card.w - 20.0f, 36.0f};
        renderer_.draw_textured_rect({r.x + 16.0f, r.y + 9.0f, 18.0f, 18.0f},
                                     get_icon(rows[i].icon), sel ? hl_col : pal.text_secondary);
        renderer_.draw_text(r.x + 46.0f, r.y + 9.0f, rows[i].label, 13.8f,
                            pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(r.x + r.w - 16.0f, r.y + 9.0f, rows[i].val, 13.0f,
                            (i == 9) ? pal.success : val_accent, TextAlign::Right, true);
    }

    renderer_.draw_text(34.0f, 512.0f,
                        "Confirm / Left-Right: Edit   |   Triangle: Reset Dir to Auto   |   Cancel: Back to Settings",
                        12.2f, pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_diagnostics(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    renderer_.draw_rect({0, 0, 960, 544},
                        pal.is_light ? Color::from_hex(0xEDF0F5, 0.96f) : Color::from_hex(0x131823, 0.98f));
    draw_iisu_backdrop(pal, "source", 0.85f);
    draw_cocoon_screen_header(pal, "Hardware & Launch Diagnostics", "back",
                              std::string(config::kTitleId) + " v" + config::kVersion, "config");

    Rect panel{28.0f, 62.0f + slide_y, 904.0f, 442.0f};
    draw_soft_shadow(panel, 22.0f, pal);
    draw_iisu_panel(panel, pal, 22);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;

    // Top 3 system health cards (Renderer/Shaders | Auto-Return Plugin | State Persistence)
    const float cw = (panel.w - 64.0f) / 3.0f;
    auto draw_info_card = [&](int idx, const char* hdr, const std::string& v1, const std::string& v2, Color badge_c) {
        Rect c{panel.x + 20.0f + idx * (cw + 12.0f), panel.y + 16.0f, cw, 74.0f};
        renderer_.draw_rect(c, pal.tile_bg, 14.0f);
        renderer_.draw_rect({c.x + 12.0f, c.y + 12.0f, 8.0f, 8.0f}, badge_c, 4.0f);
        renderer_.draw_text(c.x + 26.0f, c.y + 9.0f, hdr, 12.2f, pal.text_secondary, TextAlign::Left, true);
        renderer_.draw_text(c.x + 12.0f, c.y + 30.0f, v1, 13.5f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(c.x + 12.0f, c.y + 50.0f, v2, 11.8f, val_accent, TextAlign::Left, true);
    };

    draw_info_card(0, "Renderer & Shaders",
                   renderer_.backend_name(),
                   renderer_.supports_gpu_blur() ? "GPU Blur: ACTIVE (.gxp/GLSL)" : "GPU Blur: Fallback (SOLID)",
                   renderer_.supports_gpu_blur() ? pal.success : pal.warning);

    Color rp_c = (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled)
        ? pal.danger : (return_plugin_status_ == ReturnPluginStatus::None ? pal.text_secondary : pal.success);
    draw_info_card(1, "Auto-Return Plugin",
                   return_plugin_status_label(return_plugin_status_),
                   "VAL or RTL only (never both)",
                   rp_c);

    draw_info_card(2, "State & LaunchBox DB",
                   std::to_string(library_.games.size()) + " titles (" +
                       (library_.using_mock_data ? "Mock)" : "Live)"),
                   launchbox_db_ready_ ? "LaunchBox DB: READY" : "IGDB Cloud: READY",
                   pal.accent_start);

    // 3x3 Vita Emulator Matrix (9 official TitleIDs)
    renderer_.draw_text(panel.x + 20.0f, panel.y + 104.0f,
                        "Installed Vita Emulators & Launch Backends (ux0:app/<TitleID>/eboot.bin)",
                        13.8f, pal.text_primary, TextAlign::Left, true);

    const auto& runners = runner_statuses_;
    const float rw = (panel.w - 64.0f) / 3.0f;
    for (size_t i = 0; i < runners.size() && i < 9; ++i) {
        int r = static_cast<int>(i) / 3;
        int c = static_cast<int>(i) % 3;
        const auto& rn = runners[i];
        Rect card{panel.x + 20.0f + c * (rw + 12.0f), panel.y + 130.0f + r * 68.0f, rw, 58.0f};
        renderer_.draw_rect(card, pal.tile_bg, 12.0f);
        renderer_.draw_text(card.x + 12.0f, card.y + 8.0f, rn.name, 13.8f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(card.x + 12.0f, card.y + 27.0f, rn.title_id + "  |  " + rn.systems,
                            11.2f, pal.text_secondary, TextAlign::Left);

        Rect pill{card.x + card.w - 74.0f, card.y + 8.0f, 64.0f, 20.0f};
        renderer_.draw_rect(pill, rn.installed ? pal.success.with_alpha(0.18f) : pal.badge_bg, 10.0f);
        renderer_.draw_text(pill.x + 32.0f, pill.y + 3.5f, rn.installed ? "READY" : "ABSENT",
                            10.8f, rn.installed ? pal.success : pal.text_secondary, TextAlign::Center, true);
    }

    // Self-check result banner
    Rect banner{panel.x + 20.0f, panel.y + 344.0f, panel.w - 40.0f, 54.0f};
    renderer_.draw_rect(banner, pal.accent_start.with_alpha(pal.is_light ? 0.12f : 0.18f), 14.0f);
    renderer_.draw_text(banner.x + 16.0f, banner.y + 9.0f,
                        "Checkpoint 1 Self-Check (Atomic state.ini + 320B Adrenaline boot.bin + Runner Rescan)",
                        12.2f, pal.text_secondary, TextAlign::Left, true);
    std::string sc = diag_self_check_msg_.empty()
        ? "Press Confirm to run live hardware persistence & boot.bin check."
        : diag_self_check_msg_;
    renderer_.draw_text(banner.x + 16.0f, banner.y + 28.0f, sc, 13.2f, pal.text_primary, TextAlign::Left, true);

    renderer_.draw_text(34.0f, 514.0f,
                        "Confirm: Run Self-Check   |   Triangle: Toggle GLASS/SOLID   |   Cancel: Back to Settings",
                        12.2f, pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_blur_poc(const ThemePalette& pal) {
    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    Rect header{28, 18, 904, 54};
    draw_soft_shadow(header, 18.0f, pal);
    renderer_.draw_glass_panel(header, pal.glass_tint, pal.glass_rim, 18.0f, settings_.surface_material);
    renderer_.draw_text(header.x + 20, header.y + 10,
                        std::string(config::kDisplayName) + " - Blur Shader Proof-of-Concept (Cached 240x136 Kawase)",
                        17.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(header.x + 20, header.y + 32,
                        std::string("Backend: ") + renderer_.backend_name() +
                        "   |   Blur Passes Executed: " + std::to_string(blur_recompute_count_),
                        12.2f, pal.text_secondary);

    Rect left_card{44, 104, 418, 332};
    draw_soft_shadow(left_card, 22.0f, pal);
    renderer_.draw_glass_panel(left_card, pal.glass_tint, pal.glass_rim, 22.0f, SurfaceMaterial::Glass);
    renderer_.draw_text(left_card.x + 22, left_card.y + 22, "GLASS Surface (Cached 240x136 Blur)",
                        16.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(left_card.x + 22, left_card.y + 52,
                        renderer_.supports_gpu_blur()
                            ? "Status: ACTIVE (2-pass Kawase blur shader)"
                            : "Status: Waiting for .gxp (run tools/compile_shaders.sh)",
                        13.2f, renderer_.supports_gpu_blur() ? pal.success : pal.warning, TextAlign::Left, true);
    renderer_.draw_text(left_card.x + 22, left_card.y + 84,
                        "Samples the 1/4-res blurred backdrop target", 13.2f, pal.text_primary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 106,
                        "with edge refraction + bright rim highlight.", 13.2f, pal.text_primary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 138,
                        "In Home UI, blur only recomputes when the", 13.2f, pal.text_secondary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 160,
                        "hero image or theme changes (zero idle cost).", 13.2f, pal.text_secondary);

    Rect right_card{498, 104, 418, 332};
    draw_soft_shadow(right_card, 22.0f, pal);
    renderer_.draw_glass_panel(right_card, pal.glass_tint, pal.glass_rim, 22.0f, SurfaceMaterial::Solid);
    renderer_.draw_text(right_card.x + 22, right_card.y + 22, "SOLID Surface (Performance Option)",
                        16.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(right_card.x + 22, right_card.y + 52,
                        "Status: Zero blur pass / zero FBO switch", 13.2f, val_accent, TextAlign::Left, true);
    renderer_.draw_text(right_card.x + 22, right_card.y + 84,
                        "Always available as a fast performance mode", 13.2f, pal.text_primary);
    renderer_.draw_text(right_card.x + 22, right_card.y + 106,
                        "and clean fallback before .gxp compilation.", 13.2f, pal.text_primary);

    Rect footer{28, 466, 904, 52};
    draw_soft_shadow(footer, 16.0f, pal);
    renderer_.draw_glass_panel(footer, pal.glass_tint, pal.glass_rim, 16.0f, settings_.surface_material);
    renderer_.draw_text(footer.x + 20, footer.y + 17,
                        "Confirm / Select: Toggle Global Surface   |   Left/Right: Cycle Theme (Dark/Light/OLED)   |   Cancel: Return to Home",
                        13.2f, pal.text_primary, TextAlign::Left, true);
}

void LauncherApp::render_mock_running(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0.04f, 0.05f, 0.09f, 0.90f * ease});
    Rect card{140, 110.0f + slide_y, 680, 324};
    draw_soft_shadow(card, 24.0f, pal);
    draw_iisu_panel(card, pal);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    draw_cocoon_tile({card.x + 28, card.y + 34, 130, 130}, mock_running_item_, pal, false, false);
    renderer_.draw_text(card.x + 180, card.y + 36, "MOCK LAUNCH - SIMULATED GAME",
                        13.2f, val_accent, TextAlign::Left, true);
    renderer_.draw_text(card.x + 180, card.y + 62, mock_running_item_.title,
                        26.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(card.x + 180, card.y + 102,
                        "Platform: " + std::string(platform_short_name(mock_running_item_.platform)) +
                        "   |   Elapsed: " + std::to_string(static_cast<int>(mock_elapsed_sec_)) + "s",
                        14.0f, pal.text_secondary);
    renderer_.draw_text(card.x + 28, card.y + 190, "Saved state.ini before launch. Launch URI:", 13.0f, pal.text_secondary);
    renderer_.draw_rect({card.x + 28, card.y + 214, card.w - 56, 36}, pal.tile_bg, 10.0f);
    renderer_.draw_text(card.x + 40, card.y + 224, mock_launch_uri_.substr(0, 74), 12.8f, pal.text_primary);

    Rect ret_btn{card.x + 190, card.y + 268, 300, 38};
    renderer_.draw_rect(ret_btn, pal.accent_start, 19.0f);
    renderer_.draw_text(ret_btn.x + 150, ret_btn.y + 10, "Press Confirm or Cancel to Return",
                        14.2f, Color{1, 1, 1, 1}, TextAlign::Center, true);
}

void LauncherApp::render_silk_pod(const ThemePalette& pal) {
    // 100% Faithful Cocoon Silk Pod matching silkss2.png & silkss3.png!
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 20.0f;

    const Color silk_orange = Color::from_hex(0xFF8A34);
    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    TextureId sbg = get_ui_texture("silk_bg");
    if (sbg != kInvalidTexture) {
        renderer_.draw_textured_rect(full, sbg, {1, 1, 1, 1});
    } else {
        renderer_.draw_gradient_rect(full, Color::from_hex(0xFFD08A), Color::from_hex(0xFF8A34));
    }

    auto snap = silk_worker_.snapshot();
    const auto& items = (silk_tab_ == 0)
        ? (snap.themes.empty() ? builtin_silk_fallback_items() : snap.themes)
        : snap.assets;

    // Header pill: [O Home] Silk Pod + Right Download pill
    draw_iisu_backdrop(pal, "theme", 0.62f);
    draw_cocoon_screen_header(pal, "Silk Pod", "home",
                              snap.downloading_item ? "Downloading..." : "Download Theme",
                              "download", silk_orange);

    // Tab Switcher Pills (Themes | Asset Packs) centered in top bar with spring-gliding pill!
    Rect tab_bg{346.0f, 14.0f, 256.0f, 36.0f};
    draw_soft_shadow(tab_bg, 18.0f, pal);
    renderer_.draw_rect(tab_bg, Color{1, 1, 1, 0.94f}, 18.0f);
    Rect t0{tab_bg.x + 4.0f, tab_bg.y + 4.0f, 122.0f, 28.0f};
    Rect t1{tab_bg.x + 130.0f, tab_bg.y + 4.0f, 122.0f, 28.0f};
    float tab_t = std::clamp(silk_tab_slide_.value, 0.0f, 1.0f);
    Rect active_tab{t0.x + (t1.x - t0.x) * tab_t, t0.y, t0.w, t0.h};
    renderer_.draw_rect(active_tab, silk_orange, 14.0f);
    renderer_.draw_text(t0.x + t0.w * 0.5f, t0.y + 6.0f, "Themes", 13.0f,
                        silk_tab_ == 0 ? Color{1, 1, 1, 1} : Color::from_hex(0x52617A), TextAlign::Center, true);
    renderer_.draw_text(t1.x + t1.w * 0.5f, t1.y + 6.0f, "Assets", 13.0f,
                        silk_tab_ == 1 ? Color{1, 1, 1, 1} : Color::from_hex(0x52617A), TextAlign::Center, true);

    // Left Column: Scrollable Silk Pod Cards (matching silkss3.png!)
    Rect list_card{24.0f, 64.0f + slide_y, 412.0f, 434.0f};
    draw_soft_shadow(list_card, 22.0f, pal);
    renderer_.draw_rect(list_card, Color{1, 1, 1, 0.96f}, 22.0f);

    int total = static_cast<int>(items.size());
    int cur = (total > 0) ? std::clamp(silk_cursor_, 0, total - 1) : 0;
    if (total == 0) {
        renderer_.draw_text(list_card.x + list_card.w * 0.5f, list_card.y + 190.0f,
                            snap.loading_catalog ? "Loading Silk Pod catalog..." : "No items in this tab. Press Triangle to refresh.",
                            14.0f, Color::from_hex(0x52617A), TextAlign::Center, true);
    } else {
        int visible = std::min(total, 6);
        int start = std::clamp(cur - 2, 0, std::max(0, total - visible));
        const float row_y0 = list_card.y + 12.0f;
        const float row_step = 68.0f;

        for (int k = 1; k < visible; ++k) {
            renderer_.draw_rect({list_card.x + 18.0f, row_y0 + k * row_step - 3.0f, list_card.w - 36.0f, 1.0f},
                                Color{0.89f, 0.91f, 0.94f, 1.0f});
        }

        int sel_k = std::clamp(cur - start, 0, visible - 1);
        float hl_y = smooth_menu_highlight(row_y0 + sel_k * row_step);
        // Exact silkss3.png glowing orange rounded card border!
        float pulse = 0.88f + 0.12f * std::sin(anim_time_ * 4.4f);
        renderer_.draw_rect({list_card.x + 6.0f, hl_y - 3.0f, list_card.w - 12.0f, 67.0f},
                            silk_orange.with_alpha(0.24f * pulse), 18.0f);
        renderer_.draw_rect({list_card.x + 10.0f, hl_y, list_card.w - 20.0f, 61.0f}, Color{1, 1, 1, 1}, 15.0f);
        renderer_.draw_rect_outline({list_card.x + 10.0f, hl_y, list_card.w - 20.0f, 61.0f}, silk_orange, 3.0f, 15.0f);

        for (int k = 0; k < visible; ++k) {
            const auto& it = items[static_cast<size_t>(start + k)];
            Rect r{list_card.x + 10.0f, row_y0 + k * row_step, list_card.w - 20.0f, 61.0f};
            // Orange sticker icon on left
            renderer_.draw_rect({r.x + 10.0f, r.y + 11.5f, 38.0f, 38.0f}, silk_orange.with_alpha(0.14f), 11.0f);
            renderer_.draw_textured_rect({r.x + 18.0f, r.y + 19.5f, 22.0f, 22.0f},
                                         get_icon(it.installed ? "check" : (it.is_asset ? "palette" : "silk_store")),
                                         it.installed ? Color::from_hex(0x10B87F) : silk_orange);
            renderer_.draw_text(r.x + 58.0f, r.y + 10.0f, it.name.substr(0, 28), 15.0f,
                                Color::from_hex(0x252D3D), TextAlign::Left, true);
            std::string sub = it.author + "  |  " + it.category + (it.installed ? "  [INSTALLED]" : "");
            renderer_.draw_text(r.x + 58.0f, r.y + 33.0f, sub.substr(0, 38), 12.0f,
                                it.installed ? Color::from_hex(0x10B87F) : Color::from_hex(0x52617A), TextAlign::Left, true);
        }
    }

    // Right Column: Exact silkss2.png White-Framed Preview + White Detail Info Card!
    if (total > 0) {
        const auto& sel = items[static_cast<size_t>(cur)];
        Rect prev_frame{454.0f, 64.0f + slide_y, 482.0f, 214.0f};
        draw_soft_shadow(prev_frame, 20.0f, pal);
        renderer_.draw_rect(prev_frame, Color{1, 1, 1, 1}, 20.0f);
        Rect prev_inner{prev_frame.x + 10.0f, prev_frame.y + 10.0f, prev_frame.w - 20.0f, prev_frame.h - 20.0f};

        TextureId ptex = kInvalidTexture;
        if (!sel.preview_local_path.empty()) {
            if (sel.preview_local_path.rfind("assets/", 0) == 0) {
                ptex = get_texture(platform_.asset_root() + "/" + sel.preview_local_path.substr(7));
            } else {
                ptex = get_texture(sel.preview_local_path);
            }
        }
        if (ptex != kInvalidTexture) {
            renderer_.draw_textured_rect(prev_inner, ptex, {1, 1, 1, 1}, 13.0f);
        } else {
            renderer_.draw_gradient_rect(prev_inner, Color::from_hex(0x28D49B), Color::from_hex(0x159F74), 13.0f);
            TextureId sl = get_ui_texture("cocoon_logo");
            if (sl != kInvalidTexture) {
                renderer_.draw_textured_rect({prev_inner.x + (prev_inner.w - 200.0f) * 0.5f, prev_inner.y + 50.0f, 200.0f, 89.0f},
                                             sl, {1, 1, 1, 0.96f});
            }
        }

        Rect info_card{454.0f, 290.0f + slide_y, 482.0f, 208.0f};
        draw_soft_shadow(info_card, 20.0f, pal);
        renderer_.draw_rect(info_card, Color{1, 1, 1, 0.98f}, 20.0f);

        renderer_.draw_text(info_card.x + 20.0f, info_card.y + 14.0f, sel.name.substr(0, 34),
                            18.5f, Color::from_hex(0x252D3D), TextAlign::Left, true);
        std::string meta = sel.author + "  |  v" + sel.version +
                           (sel.date_added.empty() ? "" : ("  |  " + sel.date_added.substr(0, 10)));
        renderer_.draw_text(info_card.x + 20.0f, info_card.y + 40.0f, meta, 12.2f,
                            Color::from_hex(0x52617A), TextAlign::Left, true);

        // Feature icons row (matching silkss2.png!)
        static constexpr const char* kFeatIcons[5] = {"palette", "star", "cursor", "folder", "volume"};
        for (int fi = 0; fi < 5; ++fi) {
            renderer_.draw_textured_rect({info_card.x + 20.0f + fi * 28.0f, info_card.y + 62.0f, 18.0f, 18.0f},
                                         get_icon(kFeatIcons[fi]), silk_orange);
        }
        std::string stats = std::to_string(sel.downloads) + " DL  |  " + std::to_string(sel.likes) + " Likes";
        renderer_.draw_text(info_card.x + info_card.w - 20.0f, info_card.y + 64.0f, stats, 12.2f,
                            silk_orange, TextAlign::Right, true);

        draw_wrapped_text(info_card.x + 20.0f, info_card.y + 90.0f, info_card.w - 40.0f,
                          sel.description.empty() ? "Community Silk Pod package for Cocoon." : sel.description,
                          13.2f, Color::from_hex(0x364154), 4);

        if (snap.downloading_item) {
            Rect pbar{info_card.x + 20.0f, info_card.y + info_card.h - 28.0f, info_card.w - 40.0f, 10.0f};
            renderer_.draw_rect(pbar, Color::from_hex(0xE6EBF2), 5.0f);
            renderer_.draw_rect({pbar.x, pbar.y, std::max(10.0f, pbar.w * snap.download_progress), pbar.h}, silk_orange, 5.0f);
        } else {
            renderer_.draw_text(info_card.x + 20.0f, info_card.y + info_card.h - 28.0f,
                                sel.installed ? "Confirm: Re-apply Theme   |   Triangle: Refresh Live API"
                                              : "Confirm: Download & Apply   |   Triangle: Refresh Live API",
                                12.0f, silk_orange, TextAlign::Left, true);
        }
    }

    std::string foot = snap.status_text.empty() ? "Silk Pod - Cocoon Community Themes & Assets" : snap.status_text;
    renderer_.draw_text(28.0f, 514.0f, foot, 12.0f, Color{1, 1, 1, 0.96f}, TextAlign::Left, true);
}

void LauncherApp::render_scrape_overlay(const ThemePalette& pal) {
    // 100% Faithful Cocoon Artwork & Banner Scraper UI matching scrape.png & settingsss3.png!
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = window_ease(t);
    float slide_y = (1.0f - ease) * 18.0f;

    renderer_.draw_rect({0, 0, 960, 544},
                        pal.is_light ? Color::from_hex(0xEFF2F6, 0.98f) : Color::from_hex(0x131823, 0.99f));

    draw_iisu_backdrop(pal, "source", .85f);
    auto snap = scrape_worker_.snapshot();
    const GameItem* fallback_item = selected_item();
    if (!fallback_item || fallback_item->is_folder) {
        fallback_item = nullptr;
        for (const auto& g : library_.games) {
            if (!g.is_folder) {
                fallback_item = &g;
                break;
            }
        }
    }

    // Top bar matching scrape.png / settingsss3.png: [O <-] + animated walking Grub + progress bar + red [O X] Stop pill!
    SystemTelemetry tel = platform_.telemetry();
    const char* bk_btn = tel.enter_is_circle ? "X" : "O";
    Rect bp{22.0f, 14.0f, 68.0f, 36.0f};
    draw_soft_shadow(bp, 18.0f, pal);
    renderer_.draw_rect(bp, pal.is_light ? Color{0.90f, 0.92f, 0.95f, 1.0f} : Color::from_hex(0x252E40), 18.0f);
    renderer_.draw_rect({bp.x + 8.0f, bp.y + 7.0f, 22.0f, 22.0f}, Color::from_hex(0x8893A4), 11.0f);
    renderer_.draw_text(bp.x + 19.0f, bp.y + 11.0f, bk_btn, 11.5f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    renderer_.draw_textured_rect({bp.x + 38.0f, bp.y + 9.0f, 18.0f, 18.0f}, get_ui_texture("iisu_back"), pal.text_primary);

    // Center real 5-frame animated walking Grub caterpillar + "X out of Y games scraped" + progress bar!
    float prog = snap.syncing_launchbox
        ? snap.sub_progress
        : (snap.total_count > 0 ? static_cast<float>(snap.done_count) / static_cast<float>(snap.total_count) : 1.0f);
    std::string prog_txt = snap.syncing_launchbox
        ? snap.status_text
        : (snap.total_count > 0
               ? (std::to_string(snap.done_count) + " out of " + std::to_string(snap.total_count) + " games scraped")
               : "IGDB & LaunchBox Artwork Scraper Ready");
    int gframe = static_cast<int>(anim_time_ * 9.0f) % 5;
    TextureId gtex = get_ui_texture("grubwalk_" + std::to_string(gframe));
    float grub_bob = std::abs(std::sin(anim_time_ * 6.5f)) * 3.0f;
    if (gtex != kInvalidTexture) {
        renderer_.draw_textured_rect({236.0f, 10.0f - grub_bob, 40.0f, 40.0f}, gtex, {1, 1, 1, 1});
    } else {
        renderer_.draw_textured_rect({248.0f, 16.0f - grub_bob, 28.0f, 28.0f},
                                     get_icon("grub"), pal.accent_start);
    }
    renderer_.draw_text(286.0f, 14.0f, prog_txt, 15.5f, pal.text_primary, TextAlign::Left, true);
    Rect pbar{286.0f, 40.0f, 380.0f, 7.0f};
    renderer_.draw_rect(pbar, pal.badge_bg, 3.5f);
    renderer_.draw_rect({pbar.x, pbar.y, std::max(8.0f, pbar.w * std::clamp(prog, 0.0f, 1.0f)), pbar.h},
                        pal.accent_start, 3.5f);

    // Right red Stop / Done pill
    Color stop_col = snap.active ? Color::from_hex(0xF0566B) : pal.accent_start;
    Rect stop_pill{814.0f, 14.0f, 124.0f, 36.0f};
    draw_soft_shadow(stop_pill, 18.0f, pal);
    renderer_.draw_rect(stop_pill, stop_col, 18.0f);
    renderer_.draw_textured_rect({stop_pill.x + 14.0f, stop_pill.y + 9.0f, 18.0f, 18.0f},
                                 get_icon(snap.active ? "close" : "check"), Color{1, 1, 1, 1});
    renderer_.draw_text(stop_pill.x + 40.0f, stop_pill.y + 9.5f, snap.active ? "Stop" : "Done",
                        13.5f, Color{1, 1, 1, 1}, TextAlign::Left, true);

    // Live Preview Card (exact scrape.png & settingsss3.png composition!)
    std::string show_title = !snap.last_scraped.title.empty() ? snap.last_scraped.title
                           : (fallback_item ? fallback_item->title : "Cocoon Artwork Scraper");
    std::string show_hero  = !snap.last_scraped.hero_path.empty() ? snap.last_scraped.hero_path
                           : (fallback_item ? fallback_item->hero_path : "");
    std::string show_cover = !snap.last_scraped.cover_path.empty() ? snap.last_scraped.cover_path
                           : (fallback_item ? fallback_item->cover_path : "");
    std::string show_logo  = !snap.last_scraped.logo_path.empty() ? snap.last_scraped.logo_path
                           : (fallback_item ? fallback_item->logo_path : "");
    std::string show_desc  = !snap.last_scraped.summary.empty() ? snap.last_scraped.summary
                           : (fallback_item ? fallback_item->description : "Scrapes crisp covers, wide 720p banners, Clear Logos, and metadata from IGDB and LaunchBox Games Database.");
    std::string show_src   = !snap.last_scraped.source.empty() ? snap.last_scraped.source
                           : scrape_source_name(static_cast<ScrapeSourceMode>(std::clamp(settings_.scrape_source_mode, 0, 2)));
    std::string show_dev   = !snap.last_scraped.developer.empty() ? snap.last_scraped.developer : "IGDB & LaunchBox";
    std::string show_year  = !snap.last_scraped.release_year.empty() ? snap.last_scraped.release_year
                           : (fallback_item ? fallback_item->release_year : "");

    // Wide rounded Hero Banner showcase (matching scrape.png!)
    Rect banner{28.0f, 68.0f + slide_y, 904.0f, 224.0f};
    draw_soft_shadow(banner, 22.0f, pal);
    TextureId btex = get_texture(show_hero);
    if (btex != kInvalidTexture) {
        renderer_.draw_textured_rect(banner, btex, {1, 1, 1, 1}, 22.0f);
        renderer_.draw_gradient_rect(banner, Color{0, 0, 0, 0.05f}, Color{0, 0, 0, 0.35f}, 22.0f);
    } else {
        renderer_.draw_gradient_rect(banner, pal.accent_start, pal.accent_end, 22.0f);
    }

    // Clear Logo (if scraped from LaunchBox) floating on banner left
    if (!show_logo.empty()) {
        TextureId ltex = get_texture(show_logo);
        if (ltex != kInvalidTexture) {
            renderer_.draw_textured_rect({banner.x + 36.0f, banner.y + 42.0f, 340.0f, 140.0f}, ltex, {1, 1, 1, 1});
        }
    }

    // Floating white-framed square Cover Icon card on right of banner (exact scrape.png & settingsss3.png!)
    Rect icon_card{banner.x + banner.w - 208.0f, banner.y + 26.0f, 172.0f, 172.0f};
    draw_soft_shadow(icon_card, 24.0f, pal);
    TextureId ibg = get_ui_texture("iconbg");
    if (ibg != kInvalidTexture) {
        renderer_.draw_textured_rect(icon_card, ibg, {1, 1, 1, 1});
    } else {
        renderer_.draw_rect(icon_card, Color{1, 1, 1, 1}, 24.0f);
    }
    TextureId ctex = get_texture(show_cover);
    if (ctex != kInvalidTexture) {
        renderer_.draw_textured_rect({icon_card.x + 11.0f, icon_card.y + 11.0f, icon_card.w - 22.0f, icon_card.h - 22.0f},
                                     ctex, {1, 1, 1, 1}, 16.0f);
    }

    // Rounded White Metadata Card below banner (exact scrape.png!)
    Rect meta_card{28.0f, 306.0f + slide_y, 904.0f, 186.0f};
    draw_soft_shadow(meta_card, 22.0f, pal);
    renderer_.draw_rect(meta_card, pal.card_bg, 22.0f);

    renderer_.draw_text(meta_card.x + 24.0f, meta_card.y + 16.0f, show_title, 23.0f,
                        pal.accent_start, TextAlign::Left, true);

    // Source badge pill on top right of metadata card
    float sw = renderer_.measure_text(show_src, 12.5f, true) + 42.0f;
    Rect sp{meta_card.x + meta_card.w - 22.0f - sw, meta_card.y + 18.0f, sw, 28.0f};
    renderer_.draw_rect(sp, pal.accent_start.with_alpha(0.16f), 14.0f);
    renderer_.draw_textured_rect({sp.x + 10.0f, sp.y + 6.0f, 16.0f, 16.0f},
                                 get_icon(show_src.find("LaunchBox") != std::string::npos ? "launchbox" : "igdb"),
                                 pal.accent_start);
    renderer_.draw_text(sp.x + 30.0f, sp.y + 6.0f, show_src, 12.5f, pal.accent_start, TextAlign::Left, true);

    // Platform + Developer + Release Year line
    std::string sub_line = (fallback_item ? std::string(platform_short_name(fallback_item->platform)) : "PS Vita") +
                           "  |  " + show_dev + (show_year.empty() ? "" : ("  |  " + show_year));
    renderer_.draw_textured_rect({meta_card.x + 24.0f, meta_card.y + 52.0f, 18.0f, 18.0f},
                                 get_icon(fallback_item ? platform_icon_name(fallback_item->platform) : "psvita"),
                                 pal.text_secondary);
    renderer_.draw_text(meta_card.x + 48.0f, meta_card.y + 52.0f, sub_line, 13.8f,
                        pal.text_secondary, TextAlign::Left, true);

    draw_wrapped_text(meta_card.x + 24.0f, meta_card.y + 82.0f, meta_card.w - 48.0f,
                      show_desc, 14.2f, pal.text_primary, 4);

    renderer_.draw_text(34.0f, 510.0f,
                        snap.status_text.empty() ? "Confirm: Close   |   Triangle: Re-scrape All Titles" : snap.status_text,
                        12.5f, pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_toast(const ThemePalette& pal) {
    if (toast_timer_ <= 0.f || toast_msg_.empty()) { toast_age_ = 0; last_toast_.clear(); return; }
    if (last_toast_ != toast_msg_) { last_toast_ = toast_msg_; toast_age_ = 0; }
    toast_age_ += frame_dt_;
    float alpha = window_ease(std::min(toast_age_ / .18f, toast_timer_ / .32f));
    float slide_y = (1.0f - alpha) * -12.0f;
    float w = std::clamp(renderer_.measure_text(toast_msg_, 13.5f, true) + 58.0f, 184.0f, 680.0f);
    Rect r{config::kScreenWidth * 0.5f - w * 0.5f, 52.0f + slide_y, w, 31.0f};
    renderer_.draw_rect(r, pal.card_bg.with_alpha(0.95f * alpha), 15.5f);
    renderer_.draw_rect_outline(r, pal.accent_start.with_alpha(alpha), 1.5f, 15.5f);
    renderer_.draw_textured_rect({r.x+7, r.y+3, 25, 25}, get_ui_texture(toast_msg_.find("Friends") != std::string::npos ? "iisu_flat_friends" : "iisu_bell_icon"), {1,1,1,alpha});
    renderer_.draw_text(r.x + r.w * 0.5f + 10, r.y + 7.5f, fit_label(toast_msg_,w-50,13.5f), 13.5f,
                        pal.text_primary.with_alpha(alpha), TextAlign::Center, true);
}

}  // namespace cocoon
