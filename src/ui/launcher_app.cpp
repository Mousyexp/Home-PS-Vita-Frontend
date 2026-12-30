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
#include "platform/return_plugins.hpp"

namespace cocoon {

namespace {

float damp(float cur, float target, float speed, float dt) {
    float t = 1.0f - std::exp(-speed * dt);
    return cur + (target - cur) * t;
}

std::string format_playtime(int seconds) {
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
    // Load all real Cocoon UI chrome, wallpapers, and 35 vector icons strictly outside any GXM scene!
    const std::string ui_dir = platform_.asset_root() + "/ui/";
    static constexpr const char* kUiNames[] = {
        "iconbg", "iconshadow", "cocoon_logo", "pod_log", "pod_picnic", "pod_settings", "newfolder",
        "cursor_outlined", "cursor_corners",
    };
    for (const char* name : kUiNames) {
        TextureId t = renderer_.load_texture_png(ui_dir + name + ".png");
        if (t != kInvalidTexture) ui_cache_[name] = t;
    }

    const std::string wp_dir = platform_.asset_root() + "/placeholders/";
    static constexpr const char* kWallpapers[] = {"wallpaper_light", "wallpaper_dark", "wallpaper_mint"};
    for (const char* wp : kWallpapers) {
        TextureId t = renderer_.load_texture_png(wp_dir + wp + ".png");
        if (t != kInvalidTexture) ui_cache_[wp] = t;
    }

    static constexpr const char* kIcons[] = {
        "apps", "back", "battery", "clock", "cocoon", "dreamcast", "edit", "folder",
        "gamepad", "gb", "gba", "gbc", "genesis", "home", "info", "logpod",
        "n3ds", "n64", "nds", "nes", "picnic", "pico8", "play", "ps1",
        "psp", "psvita", "search", "settings", "snes", "sort", "star", "trophy",
        "volume", "wifi", "zoom",
    };
    for (const char* ic : kIcons) {
        TextureId t = renderer_.load_texture_png(platform_.asset_root() + "/icons/" + ic + ".png");
        icon_cache_[ic] = t;
    }
}

void LauncherApp::render_splash_frame(const std::string& status_msg) {
    // Show real Cocoon Mint Splash immediately before any disk scan so PS Vita never sits on a black screen!
    if (!startup_opts_.screenshot_path.empty()) return;
    renderer_.begin_frame(Color::from_hex(0x22C993));
    in_frame_ = true;

    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    TextureId mint_wp = get_ui_texture("wallpaper_mint");
    if (mint_wp != kInvalidTexture) {
        renderer_.draw_textured_rect(full, mint_wp, {1, 1, 1, 1});
    } else {
        renderer_.draw_gradient_rect(full, Color::from_hex(0x24CE97), Color::from_hex(0x169E74));
    }

    TextureId logo = get_ui_texture("cocoon_logo");
    if (logo != kInvalidTexture) {
        Rect lr{(config::kScreenWidth - 320.0f) * 0.5f, 168.0f, 320.0f, 142.0f};
        renderer_.draw_textured_rect(lr, logo, {1, 1, 1, 1});
    } else {
        renderer_.draw_text(config::kScreenWidth * 0.5f, 214.0f, config::kDisplayName,
                            40.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
    }

    float pill_w = std::clamp(renderer_.measure_text(status_msg, 14.5f, true) + 52.0f, 260.0f, 640.0f);
    Rect pill{(config::kScreenWidth - pill_w) * 0.5f, 344.0f, pill_w, 38.0f};
    renderer_.draw_rect(pill, Color{1.0f, 1.0f, 1.0f, 0.92f}, 19.0f);
    renderer_.draw_text(config::kScreenWidth * 0.5f, pill.y + 10.0f, status_msg,
                        14.5f, Color::from_hex(0x1D2532), TextAlign::Center, true);

    renderer_.draw_text(config::kScreenWidth * 0.5f, 498.0f,
                        std::string(config::kDisplayName) + " for PS Vita  |  v" + config::kVersion,
                        12.0f, Color{1.0f, 1.0f, 1.0f, 0.85f}, TextAlign::Center, true);

    in_frame_ = false;
    renderer_.end_frame();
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
                if (ext == ".png" || ext == ".PNG") {
                    picnic_shots_.emplace_back(entry.path().stem().string(), entry.path().string());
                    if (picnic_shots_.size() >= 24) break;
                }
            }
        }
    }
#endif
    if (picnic_shots_.empty()) {
        for (size_t i = 0; i < std::min<size_t>(6, library_.games.size()); ++i) {
            picnic_shots_.emplace_back(library_.games[i].title + " - Capture", library_.games[i].hero_path);
        }
    }
}

void LauncherApp::preload_initial_art() {
    // Warm up the selected hero + first page of tiles off-scene so Frame 1 is immediately rich
    if (const auto* sel = selected_item()) {
        if (!sel->hero_path.empty()) load_texture_offscreen(sel->hero_path);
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
    render_splash_frame("Loading Cocoon...");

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
    } else if (opts.force_overlay >= 0 && opts.force_overlay <= 15) {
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
    return_plugin_status_ = platform_.detect_return_plugin();
    installed_runners_ = platform_.installed_runners_summary();
    runner_statuses_ = platform_.query_installed_runners();

    custom_themes_ = scan_custom_themes(platform_.data_root());
    presets_ = load_home_presets(platform_.data_root());
    player_overrides_ = load_player_overrides(platform_.data_root());
    custom_folders_ = load_custom_folders(platform_.data_root());
    rom_scan_cfg_ = load_rom_scan_config(platform_.data_root());
    user_meta_ = load_user_meta(platform_.data_root());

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
    prev_overlay_ = overlay_;
    overlay_anim_ = 1.0f;

    img_loader_.start();
    if (!startup_opts_.screenshot_path.empty()) {
        preload_initial_art();
    } else {
        // Queue first page asynchronously on background worker so startup is instantaneous!
        if (const auto* sel = selected_item()) {
            if (!sel->hero_path.empty()) img_loader_.request(sel->hero_path);
            if (!sel->is_folder && !sel->cover_path.empty()) img_loader_.request(sel->cover_path);
        }
        int limit = std::min<int>(12, static_cast<int>(active_items_.size()));
        for (int i = 0; i < limit; ++i) {
            const auto& it = active_items_[static_cast<size_t>(i)];
            if (!it.is_folder && !it.cover_path.empty()) img_loader_.request(it.cover_path);
        }
    }
    blur_dirty_ = true;
    return true;
}

void LauncherApp::shutdown() {
    img_loader_.stop();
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
    frame_dt_ = std::clamp(dt_sec, 0.001f, 0.033f);

    // 1. Detect overlay transition -> crisp open spring/slide animation
    if (overlay_ != prev_overlay_) {
        prev_overlay_ = overlay_;
        overlay_anim_ = startup_opts_.screenshot_path.empty() ? 0.0f : 1.0f;
        menu_hl_init_ = false;
    }
    if (overlay_anim_ < 1.0f) {
        overlay_anim_ = std::min(1.0f, overlay_anim_ + frame_dt_ / 0.19f);
    }

    // 2. Detect selected item change -> Hero crossfade + title slide + juicy tile bounce!
    if (const auto* sel = selected_item()) {
        if (sel->id != cur_hero_item_id_) {
            if (!cur_hero_item_id_.empty()) {
                hero_fade_ = startup_opts_.screenshot_path.empty() ? 0.0f : 1.0f;
                hero_title_slide_ = startup_opts_.screenshot_path.empty() ? 14.0f : 0.0f;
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
    hero_title_slide_ = damp(hero_title_slide_, 0.0f, 18.0f, frame_dt_);

    // 3. Grid page slide & folder zoom springs
    const int rows = settings_.grid_rows;
    const int cols = (rows == 2 ? 6 : (rows == 3 ? 8 : (rows == 4 ? 10 : 12)));
    const int per_page = std::max(1, rows * cols);
    const int cur_page = (rows > 1) ? (session_.selected_index / per_page) : 0;
    if (rows > 1 && cur_page != prev_grid_page_) {
        page_slide_x_.reset((cur_page > prev_grid_page_) ? 130.0f : -130.0f);
        prev_grid_page_ = cur_page;
    }
    page_slide_x_.step(0.0f, 340.0f, 30.0f, frame_dt_);
    folder_zoom_.step(1.0f, 380.0f, 30.0f, frame_dt_);
    if (folder_alpha_ < 1.0f) {
        folder_alpha_ = std::min(1.0f, folder_alpha_ + frame_dt_ / 0.18f);
    }

    // 4. Per-tile selection spring kick + smooth scale relaxation
    const int local_sel = (rows > 1) ? (session_.selected_index % per_page) : session_.selected_index;
    if (session_.selected_index != prev_selected_index_) {
        prev_selected_index_ = session_.selected_index;
        if (!focus_on_dock_ && local_sel >= 0 && local_sel < static_cast<int>(tile_scales_.size())) {
            tile_scales_[static_cast<size_t>(local_sel)].kick(1.25f);
        }
    }
    for (size_t i = 0; i < tile_scales_.size(); ++i) {
        bool is_sel = (!focus_on_dock_ && static_cast<int>(i) == local_sel);
        float target = is_sel ? 1.075f : 1.0f;
        tile_scales_[i].step(target, 420.0f, 26.0f, frame_dt_);
    }

    // 5. Dock Pod icon spring bounce
    for (int i = 0; i < 6; ++i) {
        bool is_sel = (focus_on_dock_ && dock_index_ == i);
        dock_scales_[static_cast<size_t>(i)].step(is_sel ? 1.16f : 1.0f, 440.0f, 26.0f, frame_dt_);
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

    InputState in{};
    platform_.poll_input(in, dt_sec);
    if (in.quit_requested) return false;

    handle_input(in, dt_sec);
    update_animations(dt_sec);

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
        render_home(pal);
        switch (overlay_) {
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
            default: break;
        }
    }
    render_toast(pal);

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
    if (overlay_ == AppOverlay::MockRunningGame) {
        mock_elapsed_sec_ += dt_sec;
        handle_mock_running_input(in);
        return;
    }
    switch (overlay_) {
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
            platform_.play_sfx("select");
            if (dock_index_ == 0) {
                drawer_cursor_ = 0;
                overlay_ = AppOverlay::AppDrawer;
            } else if (dock_index_ == 1) {
                search_cursor_ = 0;
                overlay_ = AppOverlay::Search;
            } else if (dock_index_ == 2) {
                overlay_ = AppOverlay::LogPod;
            } else if (dock_index_ == 3) {
                ensure_picnic_shots_loaded();
                picnic_cursor_ = 0;
                overlay_ = AppOverlay::PicnicPod;
            } else if (dock_index_ == 4) {
                overlay_ = AppOverlay::BlurPoc;
            } else if (dock_index_ == 5) {
                settings_cursor_ = 0;
                overlay_ = AppOverlay::Settings;
            }
        }
        return;
    }

    if (n == 0) return;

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
        platform_.play_sfx("context_menu");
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

    // Direct touch support + horizontal swipe gesture (pages in grid / next-prev in 1-row!)
    if (in.touch_pressed) {
        touch_start_pos_ = in.touch_pos;
        touch_tracking_ = true;
    }
    if (in.touch_released && touch_tracking_) {
        touch_tracking_ = false;
        float dx = in.touch_pos.x - touch_start_pos_.x;
        float dy = in.touch_pos.y - touch_start_pos_.y;
        if (std::abs(dx) >= 64.0f && std::abs(dx) > std::abs(dy) * 1.4f) {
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
            platform_.play_sfx("context_menu");
            quick_cursor_ = 0;
            overlay_ = AppOverlay::QuickSettings;
            return;
        }
        float dock_y = settings_.dock_on_top ? 10.0f : (config::kScreenHeight - 62.0f);
        Rect dock_rect{config::kScreenWidth * 0.5f - 186.0f, dock_y, 372.0f, 52.0f};
        if (dock_rect.contains(in.touch_pos.x, in.touch_pos.y)) {
            int slot = std::clamp(static_cast<int>((in.touch_pos.x - dock_rect.x) / (dock_rect.w / 6.0f)), 0, 5);
            dock_index_ = slot;
            focus_on_dock_ = true;
            platform_.play_sfx("select");
            if (slot == 0) overlay_ = AppOverlay::AppDrawer;
            else if (slot == 1) overlay_ = AppOverlay::Search;
            else if (slot == 2) overlay_ = AppOverlay::LogPod;
            else if (slot == 3) { ensure_picnic_shots_loaded(); overlay_ = AppOverlay::PicnicPod; }
            else if (slot == 4) overlay_ = AppOverlay::BlurPoc;
            else if (slot == 5) overlay_ = AppOverlay::Settings;
            return;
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
    }

    sync_state_from_selection();
}

void LauncherApp::handle_game_info_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel)) {
        if (game_info_tabs_open_) {
            game_info_tabs_open_ = false;
            platform_.play_sfx("hero_info_off");
        } else {
            overlay_ = AppOverlay::None;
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
                overlay_ = AppOverlay::None;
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
    constexpr int kItems = 10;
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Start)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Up)) {
        menu_cursor_ = (menu_cursor_ + kItems - 1) % kItems;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        menu_cursor_ = (menu_cursor_ + 1) % kItems;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (menu_cursor_ == 3) {
            platform_.play_sfx(edit_grid_mode_ ? "back" : "open_edit");
        } else {
            platform_.play_sfx("select");
        }
        overlay_ = AppOverlay::None;
        switch (menu_cursor_) {
            case 0:
                search_cursor_ = 0;
                overlay_ = AppOverlay::Search;
                break;
            case 1:
                sort_mode_ = static_cast<LibrarySortMode>((static_cast<int>(sort_mode_) + 1) % 4);
                rebuild_active_list();
                toast_msg_ = std::string("Sort Order: ") + sort_mode_name(sort_mode_);
                toast_timer_ = 2.0f;
                break;
            case 2:
                create_custom_folder();
                break;
            case 3:
                edit_grid_mode_ = !edit_grid_mode_;
                edit_picked_index_ = -1;
                toast_msg_ = edit_grid_mode_ ? "Edit Grid Mode: Confirm to pick up a tile" : "Exited Edit Grid";
                toast_timer_ = 2.5f;
                break;
            case 4:
                preset_cursor_ = 0;
                overlay_ = AppOverlay::Presets;
                break;
            case 5:
                overlay_ = AppOverlay::LogPod;
                break;
            case 6:
                ensure_picnic_shots_loaded();
                picnic_cursor_ = 0;
                overlay_ = AppOverlay::PicnicPod;
                break;
            case 7:
                overlay_ = AppOverlay::BlurPoc;
                break;
            case 8:
                settings_cursor_ = 0;
                overlay_ = AppOverlay::Settings;
                break;
            case 9:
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
    constexpr int kItems = 6;
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Menu)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Up)) {
        menu_cursor_ = (menu_cursor_ + kItems - 1) % kItems;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        menu_cursor_ = (menu_cursor_ + 1) % kItems;
        platform_.play_sfx("navigate");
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
        } else if (menu_cursor_ == 3 && !sel->is_folder) {
            if (auto* g = library_.find_game_mut(sel->id)) {
                g->favorite = !g->favorite;
                platform_.play_sfx(g->favorite ? "favorite" : "toggle_off");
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
        } else if (menu_cursor_ == 4 && !sel->is_folder) {
            platform_.play_sfx("select");
            add_selected_to_custom_folder();
        } else if (menu_cursor_ == 5) {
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
    constexpr int kRows = 15;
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

    platform_.play_sfx("toggle");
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
            scan_cursor_ = 0;
            overlay_ = AppOverlay::ScanSettings;
            break;
        case 13:
            overlay_ = AppOverlay::BlurPoc;
            break;
        case 14:
            runner_statuses_ = platform_.query_installed_runners();
            installed_runners_ = platform_.installed_runners_summary();
            return_plugin_status_ = platform_.detect_return_plugin();
            overlay_ = AppOverlay::Diagnostics;
            break;
    }
    persist_state();
}

void LauncherApp::handle_app_drawer_input(const InputState& in) {
    int n = static_cast<int>(library_.games.size());
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (n > 0) {
        if (has_action(in.pressed, Action::Up)) {
            drawer_cursor_ = (drawer_cursor_ + n - 1) % n;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Down)) {
            drawer_cursor_ = (drawer_cursor_ + 1) % n;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Confirm)) {
            launch_item(library_.games[static_cast<size_t>(drawer_cursor_)]);
        }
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
        save_home_presets(platform_.data_root(), presets_);
        preset_cursor_ = static_cast<int>(presets_.size()) - 1;
        platform_.play_sfx("select");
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
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Confirm)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    }
}

void LauncherApp::handle_picnic_pod_input(const InputState& in) {
    int n = static_cast<int>(picnic_shots_.size());
    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
    } else if (n > 0) {
        if (has_action(in.pressed, Action::Left)) {
            picnic_cursor_ = (picnic_cursor_ + n - 1) % n;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Right)) {
            picnic_cursor_ = (picnic_cursor_ + 1) % n;
            platform_.play_sfx("navigate");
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

    if (has_action(in.pressed, Action::Cancel)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("back");
        return;
    }

    if (in.backspace_pressed && !search_query_.empty()) {
        search_query_.pop_back();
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
    }

    if (has_action(in.pressed, Action::Info)) {
        // Trigger Vita SceImeDialog OSK (no-op on Desktop where keyboard typing works directly)
        std::string edited;
        if (platform_.prompt_text_input("Search Library", search_query_, edited)) {
            search_query_ = edited;
            search_cursor_ = 0;
        } else {
            toast_msg_ = "Type on keyboard to filter (Vita opens OSK here)";
            toast_timer_ = 2.0f;
        }
    } else if (has_action(in.pressed, Action::Menu)) {
        search_query_.clear();
        search_platform_filter_ = -1;
        search_cursor_ = 0;
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::L1) || has_action(in.pressed, Action::R1) ||
               has_action(in.pressed, Action::Left) || has_action(in.pressed, Action::Right)) {
        int cur_idx = 0;
        for (int i = 0; i < 9; ++i) {
            if (kFilters[i] == search_platform_filter_) { cur_idx = i; break; }
        }
        int delta = (has_action(in.pressed, Action::L1) || has_action(in.pressed, Action::Left)) ? -1 : 1;
        cur_idx = (cur_idx + 9 + delta) % 9;
        search_platform_filter_ = kFilters[cur_idx];
        search_cursor_ = 0;
        platform_.play_sfx("navigate");
    }

    auto matches = filter_game_items(library_.games, search_query_, search_platform_filter_);
    int n = static_cast<int>(matches.size());
    if (n <= 0) {
        search_cursor_ = 0;
        return;
    }
    search_cursor_ = std::clamp(search_cursor_, 0, n - 1);
    if (has_action(in.pressed, Action::Up)) {
        search_cursor_ = (search_cursor_ + n - 1) % n;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Down)) {
        search_cursor_ = (search_cursor_ + 1) % n;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Confirm)) {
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
    platform_.play_sfx("launch");

    session_.last_launched_id = item.id;
    session_.last_launched_title = item.title;
    session_.last_launch_epoch = static_cast<int64_t>(std::time(nullptr));
    user_meta_.last_played_epoch[item.id] = session_.last_launch_epoch;
    save_user_meta(platform_.data_root(), user_meta_);
    persist_state();

    LaunchResult res = platform_.launch_game(item, settings_.mock_mode);
    if (res.simulated) {
        mock_running_item_ = item;
        mock_launch_uri_ = res.uri_or_command;
        mock_elapsed_sec_ = 0.0f;
        overlay_ = AppOverlay::MockRunningGame;
    } else if (!res.ok) {
        toast_msg_ = res.message;
        toast_timer_ = 3.5f;
    }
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
    // Exact 1-quad 256x256 SDF Cocoon cursor matching ref_previews/cursor.png (locked 60 FPS on Vita!)
    TextureId cur_tex = get_ui_texture(style == CursorStyle::Corner ? "cursor_corners" : "cursor_outlined");
    if (cur_tex != kInvalidTexture) {
        float breath = (style == CursorStyle::Animated) ? std::sin(anim_time_ * 4.6f) : 0.0f;
        float expand = 0.18f + breath * 0.014f;
        Rect cr{
            r.x - r.w * expand,
            r.y - r.h * expand,
            r.w * (1.0f + expand * 2.0f),
            r.h * (1.0f + expand * 2.0f),
        };
        float alpha = (style == CursorStyle::Animated) ? (0.92f + 0.08f * breath) : 0.96f;
        renderer_.draw_textured_rect(cr, cur_tex, col.with_alpha(alpha));
        return;
    }

    // Fallback outline if texture absent
    renderer_.draw_rect_outline({r.x - 2.0f, r.y - 2.0f, r.w + 4.0f, r.h + 4.0f}, col, 3.8f, radius + 2.0f);
}

void LauncherApp::draw_cocoon_tile(Rect tile, const GameItem& item, const ThemePalette& pal,
                                   bool is_sel, bool is_picked) {
    const float rad = std::clamp(tile.w * 0.21f, 10.0f, 24.0f);

    if (item.is_folder) {
        // Real Cocoon candy-colored folder icon with raised top-left folder tab + real ripped platform glyph!
        Color base = item.accent_color;
        Color top_col{
            std::min(1.0f, base.r * 1.18f + 0.08f),
            std::min(1.0f, base.g * 1.18f + 0.08f),
            std::min(1.0f, base.b * 1.18f + 0.08f),
            1.0f,
        };
        Color bot_col{
            base.r * 0.86f,
            base.g * 0.86f,
            base.b * 0.86f,
            1.0f,
        };

        float tab_h = tile.h * 0.14f;
        Rect body{tile.x, tile.y + tab_h * 0.65f, tile.w, tile.h - tab_h * 0.65f};
        draw_soft_shadow(body, rad, pal);

        // Raised top-left tab
        Rect tab{tile.x + tile.w * 0.02f, tile.y, tile.w * 0.44f, tab_h * 1.65f};
        renderer_.draw_rect(tab, top_col, std::max(6.0f, rad * 0.48f));

        // Main squircle folder body with subtle top gloss & crisp rim
        renderer_.draw_gradient_rect(body, top_col, bot_col, rad);
        renderer_.draw_rect({body.x + 2.0f, body.y + 2.0f, body.w - 4.0f, body.h * 0.28f},
                            Color{1.0f, 1.0f, 1.0f, 0.12f}, rad * 0.90f);

        // Large centered white real Cocoon platform/category glyph
        std::string icon_key = "folder";
        if (item.folder_id == "smart_favorites") icon_key = "star";
        else if (item.folder_id.rfind("smart_", 0) == 0) icon_key = platform_icon_name(item.platform);

        float isz = body.w * 0.52f;
        Rect ir{body.x + (body.w - isz) * 0.5f, body.y + (body.h - isz) * 0.5f, isz, isz};
        renderer_.draw_textured_rect(ir, get_icon(icon_key), Color{1, 1, 1, 0.97f});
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

    const bool docket_mode = (settings_.grid_rows == 1 && settings_.one_row_style == OneRowStyle::Docket);
    const bool show_top_banner = (!docket_mode && settings_.hero_style != HeroStyle::None);

    float top_offset = settings_.dock_on_top ? 70.0f : 56.0f;

    if (show_top_banner) {
        // Real Cocoon Single-Screen Top Banner Hero Section (full-bleed game/folder showcase!)
        float banner_y = settings_.dock_on_top ? 68.0f : 0.0f;
        float banner_h = settings_.dock_on_top ? 132.0f : 190.0f;
        render_hero(pal, {0.0f, banner_y, static_cast<float>(config::kScreenWidth), banner_h});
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
    render_grid_area(pal, grid_rect);

    render_dock(pal);
    if (settings_.corner_hints) render_corner_hints(pal);
}

void LauncherApp::render_status_bar(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    float y = settings_.dock_on_top ? (config::kScreenHeight - 44.0f) : 12.0f;

    // Top-Left Cocoon Capsule ([L] + Real Cocoon Icon + Title, or Back + Folder Name)
    bool in_folder = !session_.active_folder_id.empty();
    std::string label = config::kDisplayName;
    if (in_folder) {
        if (const auto* f = library_.find_folder(session_.active_folder_id)) {
            label = f->name;
        }
    }
    if (library_.using_mock_data && !in_folder) label += "  [MOCK]";
    if (edit_grid_mode_) label += "  [EDIT]";

    float left_w = std::clamp(renderer_.measure_text(label, 14.0f, true) + 78.0f, 148.0f, 440.0f);
    Rect left_pill{20.0f, y, left_w, 34.0f};
    draw_soft_shadow(left_pill, 17.0f, pal);
    renderer_.draw_glass_panel(left_pill, pal.pill_bg, pal.glass_rim, 17.0f, settings_.surface_material);

    Rect lbadge{left_pill.x + 8.0f, left_pill.y + 7.0f, 24.0f, 20.0f};
    renderer_.draw_rect(lbadge, pal.badge_bg, 10.0f);
    renderer_.draw_text(lbadge.x + 12.0f, lbadge.y + 3.5f, in_folder ? (tel.enter_is_circle ? "X" : "O") : "L",
                        11.0f, pal.text_primary, TextAlign::Center, true);
    if (in_folder) {
        renderer_.draw_textured_rect({lbadge.x + 28.0f, left_pill.y + 9.0f, 16.0f, 16.0f},
                                     get_icon("back"), pal.text_primary);
    } else {
        renderer_.draw_textured_rect({lbadge.x + 27.0f, left_pill.y + 7.5f, 19.0f, 19.0f},
                                     get_icon("cocoon"), pal.accent_start);
    }
    renderer_.draw_text(left_pill.x + 58.0f, left_pill.y + 8.5f, label, 14.0f, pal.text_primary, TextAlign::Left, true);

    // Optional Sort chip next to folder header (matching Cocoon fullscreenfolder.png)
    if (in_folder) {
        std::string sort_txt = sort_mode_name(sort_mode_);
        float sw = renderer_.measure_text(sort_txt, 12.5f, true) + 42.0f;
        Rect spill{left_pill.x + left_pill.w + 10.0f, y, sw, 34.0f};
        draw_soft_shadow(spill, 17.0f, pal);
        renderer_.draw_glass_panel(spill, pal.pill_bg, pal.glass_rim, 17.0f, settings_.surface_material);
        renderer_.draw_textured_rect({spill.x + 12.0f, spill.y + 9.0f, 16.0f, 16.0f},
                                     get_icon("sort"), pal.text_primary);
        renderer_.draw_text(spill.x + 32.0f, spill.y + 9.0f, sort_txt, 12.5f, pal.text_primary, TextAlign::Left, true);
    }

    // Top-Right Cocoon Status Capsule ([R] + Real Wi-Fi + Real Battery + % + Clock, matching iconstyle.png!)
    std::string pct_str = std::to_string(tel.battery_percent) + "%";
    float pct_w = renderer_.measure_text(pct_str, 13.0f, true);
    float clk_w = renderer_.measure_text(tel.clock_text, 13.5f, true);
    float right_w = 24.0f + 12.0f + 22.0f + 24.0f + pct_w + 14.0f + clk_w + 24.0f;
    Rect right_pill{config::kScreenWidth - 20.0f - right_w, y, right_w, 34.0f};
    last_right_pill_rect_ = right_pill;
    draw_soft_shadow(right_pill, 17.0f, pal);
    renderer_.draw_glass_panel(right_pill, pal.pill_bg, pal.glass_rim, 17.0f, settings_.surface_material);

    float rx = right_pill.x + 9.0f;
    Rect rbadge{rx, right_pill.y + 7.0f, 24.0f, 20.0f};
    renderer_.draw_rect(rbadge, pal.badge_bg, 10.0f);
    renderer_.draw_text(rbadge.x + 12.0f, rbadge.y + 3.5f, "R", 11.0f, pal.text_primary, TextAlign::Center, true);
    rx += 32.0f;

    Color wifi_col = tel.wifi_connected ? Color::from_hex(0x4A98FF) : pal.text_secondary;
    renderer_.draw_textured_rect({rx, right_pill.y + 8.0f, 18.0f, 18.0f}, get_icon("wifi"), wifi_col);
    rx += 24.0f;

    Color bat_col = (tel.battery_percent < 10) ? pal.danger
                  : (tel.battery_percent < 20 ? pal.warning : pal.success);
    if (tel.battery_percent < 10 && static_cast<int>(anim_time_ * 3.0f) % 2 == 0) {
        bat_col = pal.danger.with_alpha(0.4f);
    }
    renderer_.draw_textured_rect({rx, right_pill.y + 8.0f, 18.0f, 18.0f}, get_icon("battery"), bat_col);
    rx += 22.0f;

    renderer_.draw_text(rx, right_pill.y + 9.0f, pct_str, 13.0f, bat_col, TextAlign::Left, true);
    rx += pct_w + 14.0f;
    renderer_.draw_text(rx, right_pill.y + 8.5f, tel.clock_text, 13.5f, pal.text_primary, TextAlign::Left, true);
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
                              const std::string& icon_key, float alpha) {
        if (alpha <= 0.01f) return;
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
                renderer_.draw_textured_rect(area, wp, Color{1.0f, 1.0f, 1.0f, 0.14f * alpha});
            }
            float wm_sz = std::min(136.0f, area.h * 0.76f);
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
                renderer_.draw_textured_rect(area, hero_tex, {1, 1, 1, alpha * tex_fade});
            }
        }
    };

    std::string cur_icon = "folder";
    if (sel->folder_id == "smart_favorites") cur_icon = "star";
    else if (sel->folder_id.rfind("smart_", 0) == 0) cur_icon = platform_icon_name(sel->platform);

    // Smooth easeOutCubic crossfade between previous hero banner and current hero banner!
    float f = std::clamp(hero_fade_, 0.0f, 1.0f);
    float ease_f = 1.0f - (1.0f - f) * (1.0f - f) * (1.0f - f);
    if (ease_f < 0.99f && !prev_hero_path_.empty()) {
        draw_banner_bg(prev_hero_is_folder_, prev_hero_path_, prev_hero_color_, prev_hero_icon_, 1.0f);
        draw_banner_bg(sel->is_folder, sel->hero_path, sel->accent_color, cur_icon, ease_f);
    } else {
        draw_banner_bg(sel->is_folder, sel->hero_path, sel->accent_color, cur_icon, 1.0f);
    }

    // Subtle top + bottom scrims so white Cocoon typography pops crisply over ANY artwork
    float slide_y = hero_title_slide_;
    float text_a = std::clamp(0.30f + 0.70f * ease_f, 0.0f, 1.0f);

    if (sel->is_folder) {
        renderer_.draw_gradient_rect({area.x, area.y + area.h * 0.45f, area.w, area.h * 0.55f},
                                     Color{0, 0, 0, 0.0f}, Color{0, 0, 0, 0.28f});

        float title_y = area.y + area.h - 82.0f + slide_y;
        renderer_.draw_text(27.0f, title_y + 1.5f, sel->title, 27.5f, Color{0, 0, 0, 0.30f * text_a}, TextAlign::Left, true);
        renderer_.draw_text(26.0f, title_y, sel->title, 27.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);

        float pill_y = area.y + area.h - 40.0f + slide_y * 0.55f;
        float px = 26.0f;

        float cw = renderer_.measure_text(sel->subtitle, 13.0f, true) + 44.0f;
        renderer_.draw_rect({px, pill_y, cw, 28.0f}, Color{1, 1, 1, 0.95f * text_a}, 14.0f);
        renderer_.draw_textured_rect({px + 10.0f, pill_y + 6.0f, 16.0f, 16.0f}, get_icon(cur_icon), sel->accent_color.with_alpha(text_a));
        renderer_.draw_text(px + 32.0f, pill_y + 6.0f, sel->subtitle, 13.0f, Color::from_hex(0x252D3D, text_a), TextAlign::Left, true);
        px += cw + 10.0f;

        SystemTelemetry tel = platform_.telemetry();
        std::string open_hint = std::string("Press ") + (tel.enter_is_circle ? "O" : "X") + " to open folder";
        float hw = renderer_.measure_text(open_hint, 12.5f, true) + 26.0f;
        renderer_.draw_rect({px, pill_y, hw, 28.0f}, Color{0, 0, 0, 0.28f * text_a}, 14.0f);
        renderer_.draw_text(px + 13.0f, pill_y + 6.5f, open_hint, 12.5f, Color{1, 1, 1, 0.95f * text_a}, TextAlign::Left, true);
    } else {
        renderer_.draw_gradient_rect({area.x, area.y, area.w, 54.0f},
                                     Color{0.04f, 0.06f, 0.10f, 0.34f}, Color{0.04f, 0.06f, 0.10f, 0.0f});
        renderer_.draw_gradient_rect({area.x, area.y + area.h * 0.36f, area.w, area.h * 0.64f},
                                     Color{0.05f, 0.07f, 0.12f, 0.0f}, Color{0.05f, 0.07f, 0.12f, 0.86f});

        float title_y = area.y + area.h - 82.0f + slide_y;
        renderer_.draw_text(27.0f, title_y + 2.0f, sel->title, 26.5f, Color{0, 0, 0, 0.55f * text_a}, TextAlign::Left, true);
        renderer_.draw_text(26.0f, title_y, sel->title, 26.5f, Color{1, 1, 1, text_a}, TextAlign::Left, true);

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
                                     get_icon("clock"), Color::from_hex(0x7AB6FF, text_a));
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

        // Bottom-right player backend badge
        std::string runner = launch_backend_display_name(sel->backend);
        float rw = renderer_.measure_text(runner, 12.0f, true) + 26.0f;
        renderer_.draw_rect({area.x + area.w - 22.0f - rw, pill_y, rw, 28.0f}, Color{0.08f, 0.11f, 0.18f, 0.74f * text_a}, 14.0f);
        renderer_.draw_text(area.x + area.w - 22.0f - rw * 0.5f, pill_y + 6.5f, runner, 12.0f,
                            Color{0.92f, 0.95f, 1.0f, text_a}, TextAlign::Center, true);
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
    const float label_h = (rows <= 2) ? 19.0f : 0.0f;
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

    const int start_idx = cur_page * per_page;
    const int end_idx = std::min(total, start_idx + per_page);

    int deferred_sel_i = -1;
    Rect deferred_sel_tile{};
    float deferred_sel_label_y = 0.0f;

    auto draw_grid_slot = [&](int i, bool defer_if_selected) {
        int local = i - start_idx;
        int r = local / cols;
        int c = local % cols;
        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        bool is_picked = (edit_grid_mode_ && i == edit_picked_index_);

        float s_val = (local >= 0 && local < static_cast<int>(tile_scales_.size()))
            ? std::clamp(tile_scales_[static_cast<size_t>(local)].value, 0.94f, 1.14f)
            : (is_sel ? 1.075f : 1.0f);
        float hover_lift = std::max(0.0f, (s_val - 1.0f) / 0.075f) * 3.5f;
        float sz = tile_sz * s_val;
        float cx = origin_x + c * (tile_sz + gap) + (tile_sz - sz) * 0.5f;
        float cy = origin_y + r * (tile_sz + label_h + gap) + (tile_sz - sz) * 0.5f - hover_lift;
        Rect tile{cx, cy, sz, sz};
        float lbl_y = origin_y + r * (tile_sz + label_h + gap) + tile_sz + 4.5f;

        if (defer_if_selected && is_sel) {
            last_tile_rects_.push_back({tile, i});
            deferred_sel_i = i;
            deferred_sel_tile = tile;
            deferred_sel_label_y = lbl_y;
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
            std::string lbl = item.title;
            if (lbl.size() > 14) lbl = lbl.substr(0, 12) + "..";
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
                Color fc{item.accent_color.r * shade, item.accent_color.g * shade, item.accent_color.b * shade, 1.0f};
                renderer_.draw_quad_perspective(pts, kInvalidTexture, fc);
            } else {
                renderer_.draw_quad_perspective(pts, get_texture(item.cover_path), {shade, shade, shade, 1.0f});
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
            renderer_.draw_textured_rect({pp.x + 8.0f, pp.y + 5.0f, 15.0f, 15.0f}, get_icon("clock"), pt_col);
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
    float y = settings_.dock_on_top ? 10.0f : (config::kScreenHeight - 62.0f);
    Rect dock{config::kScreenWidth * 0.5f - 186.0f, y, 372.0f, 52.0f};
    draw_soft_shadow(dock, 26.0f, pal);
    renderer_.draw_glass_panel(dock, pal.pill_bg, pal.glass_rim, 26.0f, settings_.surface_material);

    static constexpr const char* kIcons[6] = {"apps", "search", "logpod", "picnic", "info", "settings"};
    static constexpr const char* kPodUi[6] = {nullptr, nullptr, "pod_log", "pod_picnic", nullptr, "pod_settings"};
    static constexpr const char* kLabels[6] = {"Apps", "Search", "Log Pod", "Picnic", "Blur PoC", "Settings"};
    static constexpr uint32_t kColors[6] = {0x22C993, 0x4A98FF, 0x4A98FF, 0xFF6B8B, 0x9C6CFF, 0x22C993};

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
        renderer_.draw_rect({dock_hl_x_.value - 24.0f, cy - 21.0f, 48.0f, 42.0f}, pal.accent_start, 15.0f);
    } else {
        dock_hl_init_ = false;
    }

    for (int i = 0; i < 6; ++i) {
        bool sel = (focus_on_dock_ && dock_index_ == i);
        float cx = dock.x + i * slot_w + slot_w * 0.5f;
        float sc = std::clamp(dock_scales_[static_cast<size_t>(i)].value, 0.94f, 1.24f);
        float lift = std::max(0.0f, (sc - 1.0f) / 0.16f) * 3.0f;
        Color icon_col = Color::from_hex(kColors[i]);
        TextureId pod_tex = kPodUi[i] ? get_ui_texture(kPodUi[i]) : kInvalidTexture;

        if (pod_tex != kInvalidTexture) {
            float psz = 35.0f * sc;
            Rect pr{cx - psz * 0.5f, cy - psz * 0.5f - lift, psz, psz};
            renderer_.draw_textured_rect(pr, pod_tex, {1, 1, 1, 1}, 10.0f);
        } else {
            if (!sel) {
                float bsz = 36.0f * sc;
                renderer_.draw_rect({cx - bsz * 0.5f, cy - bsz * 0.5f - lift, bsz, bsz},
                                    icon_col.with_alpha(pal.is_light ? 0.16f : 0.24f), 12.0f);
            }
            float isz = 23.0f * sc;
            renderer_.draw_textured_rect({cx - isz * 0.5f, cy - isz * 0.5f - lift, isz, isz}, get_icon(kIcons[i]),
                                         sel ? Color{1, 1, 1, 1} : icon_col);
        }

        if (sel) {
            float tip_y = settings_.dock_on_top ? (dock.y + dock.h + 6.0f) : (dock.y - 26.0f);
            float tw = renderer_.measure_text(kLabels[i], 12.5f, true) + 22.0f;
            Rect tip{cx - tw * 0.5f, tip_y - 2.0f, tw, 24.0f};
            renderer_.draw_rect(tip, pal.pill_bg, 12.0f);
            renderer_.draw_text(cx, tip_y + 2.5f, kLabels[i], 12.5f, pal.text_primary, TextAlign::Center, true);
        }
    }
}

void LauncherApp::render_corner_hints(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    const char* ok_btn = tel.enter_is_circle ? "O" : "X";
    const char* bk_btn = tel.enter_is_circle ? "X" : "O";
    float y = settings_.dock_on_top ? (config::kScreenHeight - 46.0f) : (config::kScreenHeight - 58.0f);

    // Bottom-Left Cocoon Corner Pill
    Rect lp{22.0f, y, 224.0f, 40.0f};
    draw_soft_shadow(lp, 20.0f, pal);
    renderer_.draw_glass_panel(lp, pal.pill_bg, pal.glass_rim, 20.0f, settings_.surface_material);

    auto draw_btn_pair = [&](float bx, const char* key, const char* txt) {
        renderer_.draw_rect({bx, lp.y + 9.0f, 22.0f, 22.0f}, pal.badge_bg, 11.0f);
        renderer_.draw_text(bx + 11.0f, lp.y + 13.0f, key, 11.0f, pal.text_primary, TextAlign::Center, true);
        renderer_.draw_text(bx + 27.0f, lp.y + 13.0f, txt, 11.5f, pal.text_secondary, TextAlign::Left, true);
    };
    draw_btn_pair(lp.x + 10.0f, ok_btn, "Open");
    draw_btn_pair(lp.x + 84.0f, bk_btn, "Back");
    draw_btn_pair(lp.x + 156.0f, "Sq", "Info");

    // Bottom-Right Cocoon Corner Pill
    Rect rp{config::kScreenWidth - 22.0f - 230.0f, y, 230.0f, 40.0f};
    draw_soft_shadow(rp, 20.0f, pal);
    renderer_.draw_glass_panel(rp, pal.pill_bg, pal.glass_rim, 20.0f, settings_.surface_material);

    float rx = rp.x + 11.0f;
    renderer_.draw_rect({rx, rp.y + 9.0f, 30.0f, 22.0f}, pal.badge_bg, 11.0f);
    renderer_.draw_text(rx + 15.0f, rp.y + 13.0f, "L/R", 10.5f, pal.text_primary, TextAlign::Center, true);
    renderer_.draw_textured_rect({rx + 34.0f, rp.y + 11.0f, 18.0f, 18.0f}, get_icon("zoom"), pal.accent_start);

    rx += 60.0f;
    renderer_.draw_rect({rx, rp.y + 9.0f, 24.0f, 22.0f}, pal.badge_bg, 11.0f);
    renderer_.draw_text(rx + 12.0f, rp.y + 13.0f, "Tr", 10.5f, pal.text_primary, TextAlign::Center, true);
    renderer_.draw_textured_rect({rx + 28.0f, rp.y + 11.0f, 18.0f, 18.0f}, get_icon("edit"), pal.text_primary);

    rx += 54.0f;
    renderer_.draw_rect({rx, rp.y + 9.0f, 42.0f, 22.0f}, pal.badge_bg, 11.0f);
    renderer_.draw_text(rx + 21.0f, rp.y + 13.0f, "Start", 10.5f, pal.text_primary, TextAlign::Center, true);
    renderer_.draw_text(rx + 48.0f, rp.y + 13.0f, "Menu", 11.5f, pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_game_info_overlay(const ThemePalette& pal) {
    const auto* sel = selected_item();
    if (!sel) return;

    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);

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

        // Top action row: Back pill + Game Title (left) | Cocoon Mint Launch pill (right)
        Rect back_pill{28, 370.0f + sheet_slide, 56, 34};
        renderer_.draw_rect(back_pill, Color{1, 1, 1, 0.12f * ease}, 17.0f);
        renderer_.draw_textured_rect({back_pill.x + 19, back_pill.y + 9, 16, 16}, get_icon("back"), Color{1, 1, 1, 0.92f * ease});

        renderer_.draw_text(98, 371.0f + sheet_slide, sel->title, 25.0f, Color{1, 1, 1, ease}, TextAlign::Left, true);

        Rect play_btn{760, 368.0f + sheet_slide, 172, 38};
        renderer_.draw_rect(play_btn, Color::from_hex(0x2AD89A, ease), 19.0f);
        renderer_.draw_rect({play_btn.x + 8, play_btn.y + 8, 22, 22}, Color{1, 1, 1, 0.25f * ease}, 11.0f);
        renderer_.draw_text(play_btn.x + 19, play_btn.y + 11.5f, "X", 12.0f, Color{1, 1, 1, ease}, TextAlign::Center, true);
        renderer_.draw_text(play_btn.x + 88, play_btn.y + 9.5f, "Play", 15.5f, Color{1, 1, 1, ease}, TextAlign::Center, true);
        renderer_.draw_textured_rect({play_btn.x + play_btn.w - 30, play_btn.y + 11, 16, 16},
                                     get_icon("play"), Color{1, 1, 1, ease});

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
            renderer_.draw_textured_rect({sx + 10, sy + 7, 16, 16}, get_icon("clock"), Color::from_hex(0x7AB6FF, ease));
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
    renderer_.draw_glass_panel(modal, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    static constexpr const char* kTabs[4] = {"Game Info", "Media", "Achievements", "Activity Log"};
    float tab_w = 192.0f;
    for (int t_i = 0; t_i < 4; ++t_i) {
        bool active = (t_i == game_info_tab_);
        Rect tr{modal.x + 24.0f + t_i * (tab_w + 10.0f), modal.y + 20.0f, tab_w, 36.0f};
        renderer_.draw_rect(tr, active ? pal.accent_start : pal.tile_bg, 18.0f);
        renderer_.draw_text(tr.x + tr.w * 0.5f, tr.y + 9.5f, kTabs[t_i], 14.0f,
                            active ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Center, true);
    }

    Rect body{modal.x + 24, modal.y + 74, modal.w - 48, modal.h - 120};
    if (game_info_tab_ == 0) {
        draw_cocoon_tile({body.x, body.y, 160, 160}, *sel, pal, false, false);
        renderer_.draw_text(body.x + 184, body.y + 6, sel->title, 26.5f, pal.accent_start, TextAlign::Left, true);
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
        renderer_.draw_text(body.x, body.y, "Screenshots & Media (PS Vita ux0:picture/SCREENSHOT/)", 16.5f, pal.text_primary, TextAlign::Left, true);
        for (int s = 0; s < 3; ++s) {
            Rect shot{body.x + s * 276.0f, body.y + 38.0f, 260.0f, 152.0f};
            draw_soft_shadow(shot, 14.0f, pal);
            renderer_.draw_textured_rect(shot, get_texture(sel->hero_path), {1, 1, 1, 0.95f}, 14.0f);
            renderer_.draw_rect_outline(shot, pal.glass_rim, 1.5f, 14.0f);
            renderer_.draw_text(shot.x + 10, shot.y + shot.h - 24, "Placeholder Capture #" + std::to_string(s + 1),
                                12.5f, Color{1, 1, 1, 1});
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
        renderer_.draw_text(body.x, body.y, "Activity Log & Weekly Playtime", 16.5f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(body.x, body.y + 34, "Total Playtime: " + format_playtime(sel->playtime_seconds),
                            15.5f, pal.accent_start, TextAlign::Left, true);
        const char* days[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        const float heights[7] = {0.35f, 0.55f, 0.25f, 0.80f, 0.65f, 0.95f, 0.50f};
        for (int d = 0; d < 7; ++d) {
            float bh = heights[d] * 130.0f;
            float bx = body.x + 24.0f + d * 88.0f;
            renderer_.draw_rect({bx, body.y + 210.0f - bh, 42.0f, bh}, pal.accent_start, 10.0f);
            renderer_.draw_text(bx + 21.0f, body.y + 218.0f, days[d], 12.5f, pal.text_secondary, TextAlign::Center);
        }
    }

    renderer_.draw_text(modal.x + 24, modal.y + modal.h - 30,
                        "Confirm: Launch   |   L/R or Left/Right: Switch Tabs   |   Cancel: Back",
                        12.5f, pal.text_secondary);
}

void LauncherApp::render_start_menu(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.50f) * ease});
    Rect panel{270, 56.0f + slide_y, 420, 432};
    draw_soft_shadow(panel, 22.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 22.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 24, panel.y + 15, std::string(config::kDisplayName) + " Start Menu",
                        19.0f, pal.text_primary, TextAlign::Left, true);

    std::vector<std::string> opts = {
        "Search Library",
        std::string("Sort Order: ") + sort_mode_name(sort_mode_),
        "New Custom Folder",
        "Edit Grid (Move / Reflow Tiles)",
        "Manage Home Presets",
        "Log Pod (Playtime Analytics)",
        "Picnic Pod (Screenshot Gallery)",
        "Blur Shader Proof-of-Concept",
        "Settings",
        "Rescan Library",
    };
    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        Rect r{panel.x + 18, panel.y + 52 + i * 36.0f, panel.w - 36, 31};
        renderer_.draw_rect(r, pal.tile_bg.with_alpha(0.55f), 11.0f);
    }
    float hl_y = smooth_menu_highlight(panel.y + 52 + menu_cursor_ * 36.0f);
    renderer_.draw_rect({panel.x + 18, hl_y, panel.w - 36, 31}, pal.accent_start, 11.0f);

    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 18, panel.y + 52 + i * 36.0f, panel.w - 36, 31};
        renderer_.draw_text(r.x + 14, r.y + 6.5f, opts[static_cast<size_t>(i)], 14.0f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
    }
}

void LauncherApp::render_item_menu(const ThemePalette& pal) {
    const auto* item = selected_item();
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.50f) * ease});
    Rect panel{280, 114.0f + slide_y, 400, 316};
    draw_soft_shadow(panel, 22.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 22.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 22, panel.y + 15, item ? item->title : "Item Actions",
                        17.5f, pal.text_primary, TextAlign::Left, true);

    std::string player_row = "Change Player";
    if (item && !item->is_folder) {
        player_row += " (" + std::string(launch_backend_display_name(item->backend)) + ")";
    }
    std::vector<std::string> opts = {
        "Launch Now",
        "Show Game Info",
        player_row,
        "Toggle Favorite",
        "Add to Custom Folder",
        "Move Tile (Edit Grid)",
    };
    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        Rect r{panel.x + 18, panel.y + 54 + i * 40.0f, panel.w - 36, 34};
        renderer_.draw_rect(r, pal.tile_bg.with_alpha(0.55f), 11.0f);
    }
    float hl_y = smooth_menu_highlight(panel.y + 54 + menu_cursor_ * 40.0f);
    renderer_.draw_rect({panel.x + 18, hl_y, panel.w - 36, 34}, pal.accent_start, 11.0f);

    for (int i = 0; i < static_cast<int>(opts.size()); ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 18, panel.y + 54 + i * 40.0f, panel.w - 36, 34};
        renderer_.draw_text(r.x + 14, r.y + 7.5f, opts[static_cast<size_t>(i)], 14.0f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
    }
}

void LauncherApp::render_settings_overlay(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.52f) * ease});
    Rect panel{68, 28.0f + slide_y, 824, 488};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_text(panel.x + 26, panel.y + 14, std::string(config::kDisplayName) + " Settings",
                        21.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 18,
                        std::string("Renderer: ") + renderer_.backend_name(),
                        12.5f, pal.text_secondary, TextAlign::Right, true);

    std::string custom_theme_label = (active_custom_theme_idx_ >= 0 &&
                                      active_custom_theme_idx_ < static_cast<int>(custom_themes_.size()))
        ? custom_themes_[static_cast<size_t>(active_custom_theme_idx_)].name
        : ("Built-in (" + std::to_string(custom_themes_.size()) + " installed)");

    struct Row { std::string label; std::string value; };
    std::vector<Row> rows = {
        {"Theme Mode", theme_mode_name(settings_.theme_mode)},
        {"Accent Color", kAccentPresets[static_cast<size_t>(settings_.accent_index)].name},
        {"Cursor Style", cursor_style_name(settings_.cursor_style)},
        {"Custom Theme (theme.json)", custom_theme_label},
        {"Surface Material", settings_.surface_material == SurfaceMaterial::Glass ? "GLASS (Cached Low-Res Blur)" : "SOLID (Performance)"},
        {"Grid Rows (Zoom)", std::to_string(settings_.grid_rows) + (settings_.grid_rows == 1 ? " Row" : " Rows")},
        {"One-Row Layout Style", one_row_style_name(settings_.one_row_style)},
        {"Hero Display Style", hero_style_name(settings_.hero_style)},
        {"Dock Position", settings_.dock_on_top ? "Top of Screen" : "Bottom of Screen"},
        {"Game Tile Press Action", settings_.show_info_before_launch ? "Show Info First" : "Launch Directly"},
        {"Mock Mode (Fake Library + Sim Launch)", settings_.mock_mode ? "ON" : "OFF"},
        {"UI Sound Effects (Cocoon SFX)", settings_.sound_enabled ? "ON" : "OFF"},
        {"ROM Scan Settings & Directories (RetroFlow)", rom_scan_cfg_.adrenaline_partition + " | Confirm ->"},
        {"Open Blur Shader Proof-of-Concept", "Press Confirm ->"},
        {"Hardware & Launch Diagnostics (Checkpoint 1)", "Emulators & Plugins ->"},
    };

    for (size_t i = 0; i < rows.size(); ++i) {
        if (i % 2 == 1) {
            Rect r{panel.x + 22, panel.y + 44 + static_cast<float>(i) * 26.8f, panel.w - 44, 24.5f};
            renderer_.draw_rect(r, pal.tile_bg.with_alpha(0.55f), 8.5f);
        }
    }
    float hl_y = smooth_menu_highlight(panel.y + 44 + static_cast<float>(settings_cursor_) * 26.8f);
    renderer_.draw_rect({panel.x + 22, hl_y, panel.w - 44, 24.5f}, pal.accent_start, 8.5f);

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == settings_cursor_);
        Rect r{panel.x + 22, panel.y + 44 + static_cast<float>(i) * 26.8f, panel.w - 44, 24.5f};
        renderer_.draw_text(r.x + 14, r.y + 3.0f, rows[i].label, 12.8f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(r.x + r.w - 14, r.y + 3.0f, rows[i].value, 12.8f,
                            sel ? Color{1, 1, 1, 1} : val_accent, TextAlign::Right, true);
    }

    Color rp_col = (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled)
        ? pal.danger : pal.text_secondary;
    renderer_.draw_text(panel.x + 24, panel.y + panel.h - 26,
                        std::string("Auto-Return Plugin: ") + return_plugin_status_label(return_plugin_status_),
                        12.5f, rp_col, TextAlign::Left, true);
}

void LauncherApp::render_app_drawer(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.52f) * ease});
    Rect panel{110, 52.0f + slide_y, 740, 440};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 24, panel.y + 18,
                        "App Drawer - All Titles (" + std::to_string(library_.games.size()) + ")",
                        18.5f, pal.text_primary, TextAlign::Left, true);

    int total = static_cast<int>(library_.games.size());
    int visible = std::min(total, 8);
    int start = std::max(0, drawer_cursor_ - 3);
    if (start + visible > total) start = std::max(0, total - visible);

    for (int k = 0; k < visible; ++k) {
        Rect r{panel.x + 20, panel.y + 58 + k * 44.0f, panel.w - 40, 38};
        renderer_.draw_rect(r, pal.tile_bg.with_alpha(0.60f), 11.0f);
    }
    if (visible > 0) {
        int sel_k = std::clamp(drawer_cursor_ - start, 0, visible - 1);
        float hl_y = smooth_menu_highlight(panel.y + 58 + sel_k * 44.0f);
        renderer_.draw_rect({panel.x + 20, hl_y, panel.w - 40, 38}, pal.accent_start, 11.0f);
    }

    for (int k = 0; k < visible; ++k) {
        int idx = start + k;
        const auto& g = library_.games[static_cast<size_t>(idx)];
        bool sel = (idx == drawer_cursor_);
        Rect r{panel.x + 20, panel.y + 58 + k * 44.0f, panel.w - 40, 38};
        renderer_.draw_textured_rect({r.x + 8, r.y + 5, 28, 28}, get_texture(g.cover_path), {1, 1, 1, 1}, 6.0f);
        renderer_.draw_text(r.x + 46, r.y + 10, g.title, 14.5f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(r.x + r.w - 14, r.y + 10, platform_short_name(g.platform), 12.5f,
                            sel ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Right, true);
    }
}

void LauncherApp::render_presets_overlay(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.52f) * ease});
    Rect panel{130, 68.0f + slide_y, 700, 408};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);
    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_text(panel.x + 24, panel.y + 18, "Home Presets", 20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 24, panel.y + 22, "Triangle / M: Save Current Setup",
                        12.5f, val_accent, TextAlign::Right, true);

    int visible = std::min<int>(6, static_cast<int>(presets_.size()));
    for (int i = 0; i < visible; ++i) {
        Rect r{panel.x + 20, panel.y + 62 + i * 50.0f, panel.w - 40, 44};
        renderer_.draw_rect(r, pal.tile_bg, 12.0f);
    }
    if (visible > 0) {
        int sel_i = std::clamp(preset_cursor_, 0, visible - 1);
        float hl_y = smooth_menu_highlight(panel.y + 62 + sel_i * 50.0f);
        renderer_.draw_rect({panel.x + 20, hl_y, panel.w - 40, 44}, pal.accent_start, 12.0f);
    }
    for (int i = 0; i < visible; ++i) {
        const auto& pr = presets_[static_cast<size_t>(i)];
        bool sel = (i == preset_cursor_);
        Rect r{panel.x + 20, panel.y + 62 + i * 50.0f, panel.w - 40, 44};
        renderer_.draw_text(r.x + 16, r.y + 6, pr.name, 14.5f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        std::string summary = std::string(theme_mode_name(pr.theme_mode)) + " | " +
                              (pr.surface_material == SurfaceMaterial::Glass ? "GLASS" : "SOLID") + " | " +
                              std::to_string(pr.grid_rows) + " Row" + (pr.grid_rows > 1 ? "s" : "") +
                              (pr.grid_rows == 1 ? std::string(" (") + one_row_style_name(pr.one_row_style) + ")" : "") +
                              (pr.dock_on_top ? " | Top Dock" : " | Bottom Dock");
        renderer_.draw_text(r.x + 16, r.y + 24, summary, 12.0f,
                            sel ? Color{0.92f, 0.95f, 1.0f, 1.0f} : pal.text_secondary);
    }
    renderer_.draw_text(panel.x + 24, panel.y + panel.h - 28,
                        "Confirm: Apply Preset   |   Triangle / M: Save Current   |   Cancel: Back",
                        12.0f, pal.text_secondary);
}

void LauncherApp::render_log_pod(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    Rect panel{64, 44.0f + slide_y, 832, 456};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    int total_sec = 0;
    for (const auto& g : library_.games) total_sec += g.playtime_seconds;
    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;

    renderer_.draw_text(panel.x + 26, panel.y + 18, "Log Pod - Playtime & Activity",
                        20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 22,
                        "Library Total: " + format_playtime(total_sec),
                        14.0f, val_accent, TextAlign::Right, true);

    // Top 6 played games sorted descending
    std::vector<const GameItem*> ranked;
    for (const auto& g : library_.games) ranked.push_back(&g);
    std::sort(ranked.begin(), ranked.end(), [](const GameItem* a, const GameItem* b) {
        return a->playtime_seconds > b->playtime_seconds;
    });
    int max_sec = ranked.empty() ? 1 : std::max(1, ranked[0]->playtime_seconds);

    int show = std::min<int>(6, static_cast<int>(ranked.size()));
    for (int i = 0; i < show; ++i) {
        const auto* g = ranked[static_cast<size_t>(i)];
        Rect row{panel.x + 24, panel.y + 62 + i * 56.0f, panel.w - 48, 48};
        renderer_.draw_rect(row, pal.tile_bg, 12.0f);
        renderer_.draw_textured_rect({row.x + 8, row.y + 7, 34, 34}, get_texture(g->cover_path), {1, 1, 1, 1}, 8.0f);
        renderer_.draw_text(row.x + 54, row.y + 7, g->title, 14.5f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(row.x + row.w - 14, row.y + 7, format_playtime(g->playtime_seconds),
                            13.0f, val_accent, TextAlign::Right, true);
        float frac = (static_cast<float>(g->playtime_seconds) / max_sec) * ease;
        Rect bar{row.x + 54, row.y + 30, row.w - 70, 8};
        renderer_.draw_rect(bar, pal.badge_bg, 4.0f);
        renderer_.draw_rect({bar.x, bar.y, bar.w * frac, bar.h}, g->accent_color, 4.0f);
    }
    renderer_.draw_text(panel.x + 26, panel.y + panel.h - 28,
                        "Playtime syncs from VitaAutoLauncher played.txt and launcher sessions   |   Cancel: Close",
                        12.0f, pal.text_secondary);
}

void LauncherApp::render_picnic_pod(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    Rect panel{64, 44.0f + slide_y, 832, 456};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 26, panel.y + 18, "Picnic Pod - Screenshot Gallery",
                        20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 22,
                        "Source: ux0:picture/SCREENSHOT/", 12.5f, pal.text_secondary, TextAlign::Right);

    int show = std::min<int>(6, static_cast<int>(picnic_shots_.size()));
    for (int i = 0; i < show; ++i) {
        int r = i / 3;
        int c = i % 3;
        bool sel = (i == picnic_cursor_);
        Rect card{panel.x + 24 + c * 268.0f, panel.y + 66 + r * 176.0f, 250.0f, 160.0f};
        draw_soft_shadow(card, 14.0f, pal);
        renderer_.draw_textured_rect(card, get_texture(picnic_shots_[static_cast<size_t>(i)].second),
                                     {1, 1, 1, 1}, 14.0f);
        renderer_.draw_gradient_rect({card.x, card.y + card.h - 40, card.w, 40},
                                     Color{0, 0, 0, 0.0f}, Color{0, 0, 0, 0.80f}, 14.0f);
        renderer_.draw_text(card.x + 10, card.y + card.h - 24,
                            picnic_shots_[static_cast<size_t>(i)].first.substr(0, 28),
                            12.0f, Color{1, 1, 1, 1}, TextAlign::Left, sel);
        if (sel) draw_cocoon_cursor(card, 14.0f, pal.cursor_glow, settings_.cursor_style);
        else renderer_.draw_rect_outline(card, pal.glass_rim, 1.5f, 14.0f);
    }
    renderer_.draw_text(panel.x + 26, panel.y + panel.h - 28,
                        "Left/Right: Browse Captures   |   Cancel: Close", 12.0f, pal.text_secondary);
}

void LauncherApp::render_quick_settings(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_x = (1.0f - ease) * 96.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.30f : 0.44f) * ease});
    float y = settings_.dock_on_top ? 70.0f : 48.0f;
    Rect drawer{532.0f + slide_x, y, 404, 446};
    draw_soft_shadow(drawer, 22.0f, pal);
    renderer_.draw_glass_panel(drawer, pal.card_bg, pal.glass_rim, 22.0f, settings_.surface_material);
    renderer_.draw_text(drawer.x + 20, drawer.y + 14, "Quick Settings", 18.0f, pal.text_primary, TextAlign::Left, true);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    int vol = std::clamp(platform_.get_system_volume(), 0, 30);
    struct QRow { std::string label; std::string val; Color val_col; bool custom_col; };
    std::vector<QRow> rows = {
        {"System Volume", std::to_string(vol) + " / 30", val_accent, false},
        {"Surface Material", settings_.surface_material == SurfaceMaterial::Glass ? "GLASS" : "SOLID", val_accent, false},
        {"Theme Mode", theme_mode_name(settings_.theme_mode), val_accent, false},
        {"Dock Position", settings_.dock_on_top ? "Top" : "Bottom", val_accent, false},
        {"UI Sound SFX", settings_.sound_enabled ? "ON" : "OFF", val_accent, false},
        {"Mock Mode", settings_.mock_mode ? "ON" : "OFF", val_accent, false},
        {"Export RTL PS Menu Theme", return_plugin_status_ == ReturnPluginStatus::ReturnToLauncher ? "Ready" : "N/A", val_accent, false},
        {"Sleep Vita (Standby)", sleep_armed_ ? "ARMED - Confirm!" : "Confirm ->", sleep_armed_ ? pal.warning : pal.text_secondary, true},
        {"Reboot Vita (Cold Reset)", reboot_armed_ ? "ARMED - Confirm!" : "Confirm ->", reboot_armed_ ? pal.danger : pal.text_secondary, true},
    };

    float hl_y = smooth_menu_highlight(drawer.y + 46 + static_cast<float>(quick_cursor_) * 35.0f);
    Color hl_bg = pal.accent_start;
    if (quick_cursor_ == 7 && sleep_armed_) hl_bg = pal.warning;
    else if (quick_cursor_ == 8 && reboot_armed_) hl_bg = pal.danger;
    renderer_.draw_rect({drawer.x + 14, hl_y, drawer.w - 28, 30}, hl_bg, 10.0f);

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == quick_cursor_);
        Rect r{drawer.x + 14, drawer.y + 46 + static_cast<float>(i) * 35.0f, drawer.w - 28, 30};
        renderer_.draw_text(r.x + 12, r.y + 6, rows[i].label, 13.2f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        if (i == 0) {
            Rect bar{r.x + 152, r.y + 11, 128, 8};
            renderer_.draw_rect(bar, sel ? Color{1, 1, 1, 0.30f} : pal.badge_bg, 4.0f);
            renderer_.draw_rect({bar.x, bar.y, bar.w * (static_cast<float>(vol) / 30.0f), bar.h},
                                sel ? Color{1, 1, 1, 0.95f} : pal.accent_start, 4.0f);
        }
        Color vc = sel ? Color{1, 1, 1, 1} : (rows[i].custom_col ? rows[i].val_col : val_accent);
        renderer_.draw_text(r.x + r.w - 12, r.y + 6, rows[i].val, 12.8f, vc, TextAlign::Right, true);
    }

    Rect runner_box{drawer.x + 14, drawer.y + 368, drawer.w - 28, 42};
    renderer_.draw_rect(runner_box, pal.tile_bg, 10.0f);
    renderer_.draw_text(runner_box.x + 10, runner_box.y + 5, "Detected Emulators / Runners:",
                        11.5f, pal.text_secondary, TextAlign::Left, true);
    std::string run_str = installed_runners_.empty() ? "None detected" : installed_runners_;
    if (run_str.size() > 48) run_str = run_str.substr(0, 45) + "...";
    renderer_.draw_text(runner_box.x + 10, runner_box.y + 21, run_str, 11.8f, pal.text_primary);

    renderer_.draw_text(drawer.x + 18, drawer.y + drawer.h - 24,
                        "Left/Right: Adjust   |   Select/Cancel: Close", 11.8f, pal.text_secondary);
}

void LauncherApp::render_search_overlay(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    Rect panel{64, 38.0f + slide_y, 832, 468};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    auto matches = filter_game_items(library_.games, search_query_, search_platform_filter_);
    renderer_.draw_text(panel.x + 24, panel.y + 16, "Search Library", 20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 24, panel.y + 20,
                        std::to_string(matches.size()) + (matches.size() == 1 ? " match" : " matches"),
                        13.5f, val_accent, TextAlign::Right, true);

    // Query input box
    Rect input_box{panel.x + 24, panel.y + 50, panel.w - 48, 36};
    renderer_.draw_rect(input_box, pal.tile_bg, 14.0f);
    renderer_.draw_rect_outline(input_box, pal.accent_start, 1.5f, 14.0f);
    bool blink = (static_cast<int>(anim_time_ * 2.0f) % 2 == 0);
    if (search_query_.empty()) {
        renderer_.draw_text(input_box.x + 14, input_box.y + 9,
                            "Type to filter titles, or press Square for Vita OSK...",
                            13.5f, pal.text_secondary);
    } else {
        renderer_.draw_text(input_box.x + 14, input_box.y + 9,
                            search_query_ + (blink ? "_" : ""),
                            14.5f, pal.text_primary, TextAlign::Left, true);
    }

    // 9 Platform filter chips (All, Vita, PSP, PS1, NDS, 3DS, GBA, SNES, N64)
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
    float chip_w = 81.5f;
    float chip_gap = 6.3f;
    for (int i = 0; i < 9; ++i) {
        bool active = (search_platform_filter_ == kChips[i].filter);
        Rect cr{panel.x + 24 + i * (chip_w + chip_gap), panel.y + 96, chip_w, 26};
        renderer_.draw_rect(cr, active ? pal.accent_start : pal.tile_bg, 13.0f);
        renderer_.draw_text(cr.x + cr.w * 0.5f, cr.y + 6, kChips[i].label, 12.2f,
                            active ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Center, true);
    }

    // Filtered results list
    int total = static_cast<int>(matches.size());
    if (total == 0) {
        renderer_.draw_text(panel.x + panel.w * 0.5f, panel.y + 240,
                            "No matching titles found. Press Triangle to clear filters.",
                            15.0f, pal.text_secondary, TextAlign::Center);
    } else {
        int clamped_cur = std::clamp(search_cursor_, 0, total - 1);
        int visible = std::min(total, 6);
        int start = std::max(0, clamped_cur - 2);
        if (start + visible > total) start = std::max(0, total - visible);

        for (int k = 0; k < visible; ++k) {
            Rect r{panel.x + 24, panel.y + 134 + k * 48.0f, panel.w - 48, 42};
            renderer_.draw_rect(r, pal.tile_bg, 12.0f);
        }
        int sel_k = std::clamp(clamped_cur - start, 0, visible - 1);
        float hl_y = smooth_menu_highlight(panel.y + 134 + sel_k * 48.0f);
        renderer_.draw_rect({panel.x + 24, hl_y, panel.w - 48, 42}, pal.accent_start, 12.0f);

        for (int k = 0; k < visible; ++k) {
            int idx = start + k;
            const auto* g = matches[static_cast<size_t>(idx)];
            bool sel = (idx == clamped_cur);
            Rect r{panel.x + 24, panel.y + 134 + k * 48.0f, panel.w - 48, 42};
            renderer_.draw_textured_rect({r.x + 8, r.y + 6, 30, 30}, get_texture(g->cover_path), {1, 1, 1, 1}, 7.0f);
            renderer_.draw_text(r.x + 48, r.y + 6, g->title, 14.5f,
                                sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
            std::string sub = std::string(platform_short_name(g->platform)) + "  |  " +
                              launch_backend_display_name(g->backend);
            if (!g->core_name.empty()) sub += " (" + g->core_name + ")";
            renderer_.draw_text(r.x + 48, r.y + 24, sub, 11.8f,
                                sel ? Color{0.92f, 0.96f, 1.0f, 1.0f} : pal.text_secondary);
            renderer_.draw_text(r.x + r.w - 14, r.y + 13, format_playtime(g->playtime_seconds), 12.5f,
                                sel ? Color{1, 1, 1, 1} : val_accent, TextAlign::Right, true);
        }
    }

    renderer_.draw_text(panel.x + 24, panel.y + panel.h - 28,
                        "Confirm: Launch   |   L/R: Platform   |   Square: Vita OSK   |   Triangle: Clear   |   Cancel: Close",
                        11.8f, pal.text_secondary);
}

void LauncherApp::render_player_picker(const ThemePalette& pal) {
    const auto* sel = selected_item();
    if (!sel || sel->is_folder) return;

    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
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
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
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
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    Rect panel{68, 32.0f + slide_y, 824, 480};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_text(panel.x + 26, panel.y + 16, "ROM Scan Settings & Directories",
                        20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 20,
                        "Saved to rom_dirs.ini", 12.5f, pal.text_secondary, TextAlign::Right);

    auto dir_label = [&](PlatformKind p, const char* fallback) -> std::string {
        auto it = rom_scan_cfg_.custom_rom_dirs.find(static_cast<int>(p));
        if (it != rom_scan_cfg_.custom_rom_dirs.end() && !it->second.empty()) return it->second;
        return std::string("Auto (") + fallback + ")";
    };

    struct SRow { std::string label; std::string val; };
    std::vector<SRow> rows = {
        {"Adrenaline Partition (PSP / PS1)", rom_scan_cfg_.adrenaline_partition + "pspemu/"},
        {"Auto-Import RetroFlow ROMs, Covers & BGs", rom_scan_cfg_.scan_retroflow_dirs ? "ON (ux0:data/RetroFlow/)" : "OFF"},
        {"Scan RetroArch .lpl Playlists (Deduplicated)", rom_scan_cfg_.scan_retroarch_playlists ? "ON" : "OFF"},
        {"PS1 ROM Folder (CHD/PBP/CUE/M3U)", dir_label(PlatformKind::Ps1, "RetroFlow + ux0:roms/ps1")},
        {"GBA ROM Folder (GBA/ZIP/7Z)", dir_label(PlatformKind::Gba, "RetroFlow + ux0:roms/gba")},
        {"SNES ROM Folder (SFC/SMC/ZIP)", dir_label(PlatformKind::Snes, "RetroFlow + ux0:roms/snes")},
        {"N64 ROM Folder (DaedalusX64)", dir_label(PlatformKind::N64, "RetroFlow + DaedalusX64/Roms")},
        {"NDS ROM Folder (DSVita)", dir_label(PlatformKind::Nds, "RetroFlow + ux0:data/dsvita")},
        {"3DS ROM Folder (Azahar)", dir_label(PlatformKind::N3ds, "RetroFlow + ux0:data/azahar/roms")},
        {"Rescan Full Library Now", "Press Confirm ->"},
    };

    for (size_t i = 0; i < rows.size(); ++i) {
        Rect r{panel.x + 22, panel.y + 52 + static_cast<float>(i) * 38.5f, panel.w - 44, 33};
        renderer_.draw_rect(r, pal.tile_bg, 10.0f);
    }
    float hl_y = smooth_menu_highlight(panel.y + 52 + static_cast<float>(scan_cursor_) * 38.5f);
    renderer_.draw_rect({panel.x + 22, hl_y, panel.w - 44, 33},
                        (scan_cursor_ == 9) ? pal.success : pal.accent_start, 10.0f);

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == scan_cursor_);
        Rect r{panel.x + 22, panel.y + 52 + static_cast<float>(i) * 38.5f, panel.w - 44, 33};
        renderer_.draw_text(r.x + 14, r.y + 8, rows[i].label, 13.2f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(r.x + r.w - 14, r.y + 8, rows[i].val, 12.8f,
                            sel ? Color{1, 1, 1, 1} : val_accent, TextAlign::Right, true);
    }

    renderer_.draw_text(panel.x + 26, panel.y + panel.h - 26,
                        "Confirm / Left-Right: Edit   |   Triangle: Reset Dir to Auto   |   Cancel: Back to Settings",
                        12.0f, pal.text_secondary);
}

void LauncherApp::render_diagnostics(const ThemePalette& pal) {
    float t = std::clamp(overlay_anim_, 0.0f, 1.0f);
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 24.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, (pal.is_light ? 0.34f : 0.54f) * ease});
    Rect panel{54, 30.0f + slide_y, 852, 484};
    draw_soft_shadow(panel, 24.0f, pal);
    renderer_.draw_glass_panel(panel, pal.card_bg, pal.glass_rim, 24.0f, settings_.surface_material);

    Color val_accent = pal.is_light ? pal.accent_start : pal.accent_end;
    renderer_.draw_text(panel.x + 26, panel.y + 16, "Hardware & Launch Diagnostics",
                        20.5f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 20,
                        std::string("TitleID: ") + config::kTitleId + "  |  v" + config::kVersion,
                        12.5f, pal.text_secondary, TextAlign::Right);

    // Top 3 system health cards (Renderer/Shaders | Auto-Return Plugin | State Persistence)
    const float cw = (panel.w - 72.0f) / 3.0f;
    auto draw_info_card = [&](int idx, const char* hdr, const std::string& v1, const std::string& v2, Color badge_c) {
        Rect c{panel.x + 24.0f + idx * (cw + 12.0f), panel.y + 52.0f, cw, 74.0f};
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

    draw_info_card(2, "State & Library",
                   std::to_string(library_.games.size()) + " titles (" +
                       (library_.using_mock_data ? "Mock)" : "Live)"),
                   "Data: " + platform_.data_root().substr(0, 26),
                   pal.accent_start);

    // 3x3 Vita Emulator Matrix (9 official TitleIDs)
    renderer_.draw_text(panel.x + 26, panel.y + 138,
                        "Installed Vita Emulators & Launch Backends (ux0:app/<TitleID>/eboot.bin)",
                        13.8f, pal.text_primary, TextAlign::Left, true);

    const auto& runners = runner_statuses_;
    const float rw = (panel.w - 72.0f) / 3.0f;
    for (size_t i = 0; i < runners.size() && i < 9; ++i) {
        int r = static_cast<int>(i) / 3;
        int c = static_cast<int>(i) % 3;
        const auto& rn = runners[i];
        Rect card{panel.x + 24.0f + c * (rw + 12.0f), panel.y + 164.0f + r * 68.0f, rw, 58.0f};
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
    Rect banner{panel.x + 24.0f, panel.y + 378.0f, panel.w - 48.0f, 54.0f};
    renderer_.draw_rect(banner, pal.accent_start.with_alpha(pal.is_light ? 0.12f : 0.18f), 14.0f);
    renderer_.draw_text(banner.x + 16.0f, banner.y + 9.0f,
                        "Checkpoint 1 Self-Check (Atomic state.ini + 320B Adrenaline boot.bin + Runner Rescan)",
                        12.2f, pal.text_secondary, TextAlign::Left, true);
    std::string sc = diag_self_check_msg_.empty()
        ? "Press Confirm to run live hardware persistence & boot.bin check."
        : diag_self_check_msg_;
    renderer_.draw_text(banner.x + 16.0f, banner.y + 28.0f, sc, 13.2f, pal.text_primary, TextAlign::Left, true);

    renderer_.draw_text(panel.x + 26, panel.y + panel.h - 26,
                        "Confirm: Run Self-Check   |   Triangle: Toggle GLASS/SOLID   |   Cancel: Back to Settings",
                        12.0f, pal.text_secondary);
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
    float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
    float slide_y = (1.0f - ease) * 20.0f;

    renderer_.draw_rect({0, 0, 960, 544}, Color{0.04f, 0.05f, 0.09f, 0.90f * ease});
    Rect card{140, 110.0f + slide_y, 680, 324};
    draw_soft_shadow(card, 24.0f, pal);
    renderer_.draw_glass_panel(card, pal.card_bg, pal.accent_start, 24.0f, settings_.surface_material);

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

void LauncherApp::render_toast(const ThemePalette& pal) {
    if (toast_timer_ <= 0.0f || toast_msg_.empty()) return;
    float alpha = std::clamp(toast_timer_ * 2.2f, 0.0f, 1.0f);
    float slide_y = (1.0f - alpha) * -10.0f;
    float w = std::clamp(renderer_.measure_text(toast_msg_, 13.5f, true) + 38.0f, 184.0f, 680.0f);
    Rect r{config::kScreenWidth * 0.5f - w * 0.5f, 52.0f + slide_y, w, 31.0f};
    renderer_.draw_rect(r, pal.card_bg.with_alpha(0.95f * alpha), 15.5f);
    renderer_.draw_rect_outline(r, pal.accent_start.with_alpha(alpha), 1.5f, 15.5f);
    renderer_.draw_text(r.x + r.w * 0.5f, r.y + 7.5f, toast_msg_, 13.5f,
                        pal.text_primary.with_alpha(alpha), TextAlign::Center, true);
}

}  // namespace cocoon
