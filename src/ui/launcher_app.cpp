#include "ui/launcher_app.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include "core/config.hpp"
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

}  // namespace

LauncherApp::LauncherApp(IPlatform& platform, IRenderer& renderer)
    : platform_(platform), renderer_(renderer) {}

LauncherApp::~LauncherApp() { shutdown(); }

bool LauncherApp::init(const StartupOptions& opts) {
    startup_opts_ = opts;
    settings_.mock_mode = config::kDefaultMockMode || opts.force_mock_mode || !platform_.is_vita_hardware_build();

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
    } else if (opts.force_overlay >= 0 && opts.force_overlay <= 7) {
        overlay_ = static_cast<AppOverlay>(opts.force_overlay);
        if (overlay_ == AppOverlay::GameInfo) game_info_tabs_open_ = true;
    }

    platform_.set_sound_enabled(settings_.sound_enabled);
    return_plugin_status_ = platform_.detect_return_plugin();

    library_ = scan_library(platform_.asset_root(), settings_.mock_mode);

    // Ingest VitaAutoLauncher played.txt sessions if active
    std::vector<std::pair<std::string, int>> played;
    if (platform_.consume_playtime_logs(played)) {
        for (const auto& [tid, secs] : played) {
            if (auto* g = library_.find_game_mut(tid)) {
                g->playtime_seconds += secs;
            }
        }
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
    }
    blur_dirty_ = true;
    return true;
}

void LauncherApp::shutdown() {
    persist_state();
    for (auto& [path, tid] : tex_cache_) {
        if (tid != kInvalidTexture) renderer_.destroy_texture(tid);
    }
    tex_cache_.clear();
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

TextureId LauncherApp::get_texture(const std::string& path) {
    if (path.empty()) return kInvalidTexture;
    auto it = tex_cache_.find(path);
    if (it != tex_cache_.end()) return it->second;
    TextureId tid = renderer_.load_texture_png(path);
    tex_cache_[path] = tid;
    return tid;
}

TextureId LauncherApp::get_icon(const std::string& name) {
    return get_texture(platform_.asset_root() + "/icons/" + name + ".png");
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
    if (!active_items_.empty()) {
        session_.selected_index = std::clamp(session_.selected_index, 0,
                                             static_cast<int>(active_items_.size()) - 1);
    } else {
        session_.selected_index = 0;
    }
    cursor_initialized_ = false;
    blur_dirty_ = true;
}

void LauncherApp::restore_selection_from_state() {
    if (active_items_.empty()) return;
    if (!session_.selected_item_id.empty()) {
        for (size_t i = 0; i < active_items_.size(); ++i) {
            if (active_items_[i].id == session_.selected_item_id) {
                session_.selected_index = static_cast<int>(i);
                return;
            }
        }
    }
    session_.selected_index = std::clamp(session_.selected_index, 0,
                                         static_cast<int>(active_items_.size()) - 1);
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

bool LauncherApp::tick_and_render(float dt_sec) {
    anim_time_ += dt_sec;
    if (toast_timer_ > 0.0f) toast_timer_ = std::max(0.0f, toast_timer_ - dt_sec);

    InputState in{};
    platform_.poll_input(in, dt_sec);
    if (in.quit_requested) return false;

    handle_input(in, dt_sec);

    ThemePalette pal = resolve_palette(settings_.theme_mode, settings_.accent_index);

    // Check if low-res cached blur needs refreshing (only when hero/theme/accent/blur-poc changes!)
    std::string cur_hero;
    if (const auto* sel = selected_item()) cur_hero = sel->hero_path;
    if (overlay_ == AppOverlay::BlurPoc) {
        blur_dirty_ = true;  // Blur PoC animates background orbs so live blur is visibly proven
    } else if (cur_hero != last_blur_hero_path_ ||
               settings_.theme_mode != last_blur_theme_ ||
               settings_.accent_index != last_blur_accent_) {
        blur_dirty_ = true;
    }

    renderer_.begin_frame(pal.bg_top);

    // Step 1: Update cached low-res 240x136 blur ONLY when dirty AND Glass is needed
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
            ++blur_recompute_count_;
        }
    }

    // Step 2: Render full-res backdrop + active view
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
            default: break;
        }
    }
    render_toast(pal);

    // Optional automated screenshot capture for Desktop verification
    ++frame_count_;
    if (!startup_opts_.screenshot_path.empty() && !screenshot_taken_ &&
        frame_count_ >= std::max(2, startup_opts_.screenshot_after_frames)) {
        renderer_.capture_screenshot_png(startup_opts_.screenshot_path);
        screenshot_taken_ = true;
        renderer_.end_frame();
        return false;
    }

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
        case AppOverlay::None:       handle_home_input(in); break;
        case AppOverlay::GameInfo:   handle_game_info_input(in); break;
        case AppOverlay::StartMenu:  handle_start_menu_input(in); break;
        case AppOverlay::ItemMenu:   handle_item_menu_input(in); break;
        case AppOverlay::Settings:   handle_settings_input(in); break;
        case AppOverlay::AppDrawer:  handle_app_drawer_input(in); break;
        case AppOverlay::BlurPoc:    handle_blur_poc_input(in); break;
        default: break;
    }
}

void LauncherApp::handle_home_input(const InputState& in) {
    const int n = static_cast<int>(active_items_.size());
    const int rows = settings_.grid_rows;
    const int cols = (rows == 1) ? std::max(1, n) : (rows == 2 ? 5 : (rows == 3 ? 6 : 7));

    if (has_action(in.pressed, Action::Start)) {
        platform_.play_sfx("select");
        menu_cursor_ = 0;
        overlay_ = AppOverlay::StartMenu;
        return;
    }
    if (has_action(in.pressed, Action::Select)) {
        // Quick toggle Glass / Solid surface to compare performance & look instantly
        settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
            ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
        blur_dirty_ = true;
        platform_.play_sfx("toggle");
        toast_msg_ = (settings_.surface_material == SurfaceMaterial::Glass)
            ? "Surface: GLASS (Cached Low-Res Blur)" : "Surface: SOLID (Performance Mode)";
        toast_timer_ = 2.0f;
        persist_state();
        return;
    }

    if (focus_on_dock_) {
        if (has_action(in.pressed, Action::Left)) {
            dock_index_ = (dock_index_ + 4) % 5;
            platform_.play_sfx("navigate");
        } else if (has_action(in.pressed, Action::Right)) {
            dock_index_ = (dock_index_ + 1) % 5;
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
                enter_folder("smart_favorites");
                focus_on_dock_ = false;
            } else if (dock_index_ == 2) {
                cycle_zoom(1);
            } else if (dock_index_ == 3) {
                overlay_ = AppOverlay::BlurPoc;
            } else if (dock_index_ == 4) {
                settings_cursor_ = 0;
                overlay_ = AppOverlay::Settings;
            }
        }
        return;
    }

    if (n == 0) return;

    // Docket XMB downward folder expansion when rows==1 && OneRowStyle::Docket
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
            if (edit_grid_mode_ && edit_picked_index_ >= 0) {
                // Live tile reflow swap in Edit Grid mode!
                std::swap(active_items_[static_cast<size_t>(cur)],
                          active_items_[static_cast<size_t>(next)]);
                edit_picked_index_ = next;
                if (session_.active_folder_id.empty()) library_.home_items = active_items_;
            }
            session_.selected_index = next;
            platform_.play_sfx("navigate");
        }
    }

    if (has_action(in.pressed, Action::L1)) cycle_zoom(-1);
    if (has_action(in.pressed, Action::R1)) cycle_zoom(1);

    if (has_action(in.pressed, Action::Info)) {
        if (const auto* sel = selected_item(); sel && !sel->is_folder) {
            platform_.play_sfx("select");
            game_info_tab_ = 0;
            game_info_tabs_open_ = false;
            overlay_ = AppOverlay::GameInfo;
        }
    } else if (has_action(in.pressed, Action::Menu)) {
        platform_.play_sfx("select");
        menu_cursor_ = 0;
        overlay_ = AppOverlay::ItemMenu;
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (edit_grid_mode_) {
            if (edit_picked_index_ < 0) {
                edit_picked_index_ = session_.selected_index;
                edit_undo_snapshot_ = active_items_;
                platform_.play_sfx("select");
                toast_msg_ = "Tile picked up - move with D-pad, Confirm to drop";
                toast_timer_ = 2.0f;
            } else {
                edit_picked_index_ = -1;
                platform_.play_sfx("toggle");
                toast_msg_ = "Tile placed";
                toast_timer_ = 1.5f;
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

    // Touch tap on dock / tiles
    if (in.touch_pressed) {
        float dock_y = settings_.dock_on_top ? 10.0f : (config::kScreenHeight - 62.0f);
        Rect dock_rect{config::kScreenWidth * 0.5f - 170.0f, dock_y, 340.0f, 52.0f};
        if (dock_rect.contains(in.touch_pos.x, in.touch_pos.y)) {
            int slot = std::clamp(static_cast<int>((in.touch_pos.x - dock_rect.x) / (dock_rect.w / 5.0f)), 0, 4);
            dock_index_ = slot;
            focus_on_dock_ = true;
            platform_.play_sfx("select");
            if (slot == 0) overlay_ = AppOverlay::AppDrawer;
            else if (slot == 1) { enter_folder("smart_favorites"); focus_on_dock_ = false; }
            else if (slot == 2) cycle_zoom(1);
            else if (slot == 3) overlay_ = AppOverlay::BlurPoc;
            else if (slot == 4) overlay_ = AppOverlay::Settings;
        }
    }

    sync_state_from_selection();
}

void LauncherApp::handle_game_info_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel)) {
        if (game_info_tabs_open_) {
            game_info_tabs_open_ = false;
        } else {
            overlay_ = AppOverlay::None;
        }
        platform_.play_sfx("back");
    } else if (has_action(in.pressed, Action::Info)) {
        game_info_tabs_open_ = !game_info_tabs_open_;
        platform_.play_sfx("select");
    } else if (has_action(in.pressed, Action::Left) || has_action(in.pressed, Action::L1)) {
        game_info_tabs_open_ = true;
        game_info_tab_ = (game_info_tab_ + 3) % 4;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Right) || has_action(in.pressed, Action::R1)) {
        game_info_tabs_open_ = true;
        game_info_tab_ = (game_info_tab_ + 1) % 4;
        platform_.play_sfx("navigate");
    } else if (has_action(in.pressed, Action::Confirm)) {
        if (const auto* sel = selected_item()) {
            launch_item(*sel);
        }
    }
}

void LauncherApp::handle_start_menu_input(const InputState& in) {
    constexpr int kItems = 6;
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
        platform_.play_sfx("select");
        overlay_ = AppOverlay::None;
        switch (menu_cursor_) {
            case 0:
                edit_grid_mode_ = !edit_grid_mode_;
                edit_picked_index_ = -1;
                toast_msg_ = edit_grid_mode_ ? "Edit Grid Mode: Confirm to pick up a tile" : "Exited Edit Grid";
                toast_timer_ = 2.5f;
                break;
            case 1:
                cycle_zoom(1);
                break;
            case 2:
                settings_.one_row_style = static_cast<OneRowStyle>((static_cast<int>(settings_.one_row_style) + 1) % 4);
                settings_.grid_rows = 1;
                toast_msg_ = std::string("One-Row Mode: ") + one_row_style_name(settings_.one_row_style);
                toast_timer_ = 2.0f;
                persist_state();
                break;
            case 3:
                overlay_ = AppOverlay::BlurPoc;
                break;
            case 4:
                settings_cursor_ = 0;
                overlay_ = AppOverlay::Settings;
                break;
            case 5:
                library_ = scan_library(platform_.asset_root(), settings_.mock_mode);
                rebuild_active_list();
                toast_msg_ = "Library rescanned (" + std::to_string(library_.games.size()) + " titles)";
                toast_timer_ = 2.0f;
                break;
        }
    }
}

void LauncherApp::handle_item_menu_input(const InputState& in) {
    constexpr int kItems = 4;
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
        platform_.play_sfx("select");
        if (menu_cursor_ == 0) {
            activate_selected_item(/*bypass_info=*/true);
        } else if (menu_cursor_ == 1 && !sel->is_folder) {
            game_info_tab_ = 0;
            game_info_tabs_open_ = true;
            overlay_ = AppOverlay::GameInfo;
        } else if (menu_cursor_ == 2 && !sel->is_folder) {
            if (auto* g = library_.find_game_mut(sel->id)) {
                g->favorite = !g->favorite;
                toast_msg_ = g->favorite ? ("Favorited " + g->title) : ("Unfavorited " + g->title);
                toast_timer_ = 2.0f;
            }
            rebuild_active_list();
        } else if (menu_cursor_ == 3) {
            edit_grid_mode_ = true;
            edit_picked_index_ = session_.selected_index;
            edit_undo_snapshot_ = active_items_;
            toast_msg_ = "Moving tile - D-pad to move, Confirm to place";
            toast_timer_ = 2.5f;
        }
    }
}

void LauncherApp::handle_settings_input(const InputState& in) {
    constexpr int kRows = 11;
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
            settings_.surface_material = (settings_.surface_material == SurfaceMaterial::Glass)
                ? SurfaceMaterial::Solid : SurfaceMaterial::Glass;
            blur_dirty_ = true;
            break;
        case 3:
            settings_.grid_rows = std::clamp(settings_.grid_rows + delta, 1, 5);
            break;
        case 4:
            settings_.one_row_style = static_cast<OneRowStyle>((static_cast<int>(settings_.one_row_style) + 4 + delta) % 4);
            break;
        case 5:
            settings_.hero_style = static_cast<HeroStyle>((static_cast<int>(settings_.hero_style) + 3 + delta) % 3);
            blur_dirty_ = true;
            break;
        case 6:
            settings_.dock_on_top = !settings_.dock_on_top;
            break;
        case 7:
            settings_.show_info_before_launch = !settings_.show_info_before_launch;
            break;
        case 8:
            settings_.mock_mode = !settings_.mock_mode;
            library_ = scan_library(platform_.asset_root(), settings_.mock_mode);
            rebuild_active_list();
            break;
        case 9:
            settings_.sound_enabled = !settings_.sound_enabled;
            platform_.set_sound_enabled(settings_.sound_enabled);
            break;
        case 10:
            overlay_ = AppOverlay::BlurPoc;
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

void LauncherApp::handle_mock_running_input(const InputState& in) {
    if (has_action(in.pressed, Action::Cancel) || has_action(in.pressed, Action::Confirm) ||
        has_action(in.pressed, Action::Start)) {
        // Simulate returning to launcher: reload persisted state.ini & credit mock playtime!
        int delta_sec = std::max(1, static_cast<int>(std::round(mock_elapsed_sec_)));
        if (auto* g = library_.find_game_mut(mock_running_item_.id)) {
            g->playtime_seconds += delta_sec;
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
        platform_.play_sfx("select");
        game_info_tab_ = 0;
        game_info_tabs_open_ = false;
        overlay_ = AppOverlay::GameInfo;
        return;
    }
    launch_item(*sel);
}

void LauncherApp::launch_item(const GameItem& item) {
    platform_.play_sfx("launch");

    // CRITICAL: Always save exact launcher position before launching!
    session_.last_launched_id = item.id;
    session_.last_launched_title = item.title;
    session_.last_launch_epoch = static_cast<int64_t>(std::time(nullptr));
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
    rebuild_active_list();
    platform_.play_sfx("folder_open");
    persist_state();
}

void LauncherApp::exit_folder() {
    std::string prev_folder = session_.active_folder_id;
    session_.active_folder_id.clear();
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
    platform_.play_sfx(delta > 0 ? "zoom_out" : "zoom_in");
    toast_msg_ = "Grid Zoom: " + std::to_string(settings_.grid_rows) +
                 (settings_.grid_rows == 1 ? std::string(" Row (") + one_row_style_name(settings_.one_row_style) + ")"
                                           : " Rows");
    toast_timer_ = 1.8f;
    persist_state();
}

void LauncherApp::render_backdrop(const ThemePalette& pal, bool for_blur_capture) {
    const Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    renderer_.draw_gradient_rect(full, pal.bg_top, pal.bg_bottom);

    if (overlay_ == AppOverlay::BlurPoc) {
        // High-contrast moving bands and orbs so the Kawase blur effect is unmistakable
        float wave = std::sin(anim_time_ * 1.1f) * 32.0f;
        renderer_.draw_rect({40, 40, 260, 260}, pal.accent_start.with_alpha(0.75f), 130.0f);
        renderer_.draw_rect({640 + wave, 90, 260, 260}, Color::from_hex(0xF26A8D, 0.72f), 130.0f);
        renderer_.draw_rect({320 - wave, 260, 320, 210}, Color::from_hex(0x36C9A5, 0.68f), 105.0f);
        // Sharp vertical stripes behind the glass cards to make blur softness crystal clear
        for (int i = 0; i < 16; ++i) {
            Color stripe = (i % 2 == 0) ? Color::from_rgba8(255, 255, 255, 42)
                                        : Color::from_rgba8(0, 0, 0, 34);
            renderer_.draw_rect({static_cast<float>(i * 60), 0, 24, 544}, stripe);
        }
        return;
    }

    const auto* sel = selected_item();
    if (sel && settings_.hero_style != HeroStyle::None) {
        TextureId hero_tex = get_texture(sel->hero_path);
        if (hero_tex != kInvalidTexture) {
            if (settings_.hero_style == HeroStyle::Fullscreen || for_blur_capture) {
                renderer_.draw_textured_rect(full, hero_tex, Color{1, 1, 1, 0.68f});
                renderer_.draw_gradient_rect(full, pal.bg_top.with_alpha(0.28f), pal.bg_bottom.with_alpha(0.82f));
            } else {
                // Vignette hero band across the top half
                Rect hero_band{0, 0, static_cast<float>(config::kScreenWidth), 265.0f};
                renderer_.draw_textured_rect(hero_band, hero_tex, Color{1, 1, 1, 0.85f});
                renderer_.draw_gradient_rect(hero_band, pal.bg_top.with_alpha(0.10f), pal.bg_bottom.with_alpha(0.95f));
            }
        }
    }
}

void LauncherApp::render_home(const ThemePalette& pal) {
    render_status_bar(pal);

    // Return-plugin conflict banner (never run VAL and Return-to-Launcher together!)
    float top_offset = settings_.dock_on_top ? 68.0f : 48.0f;
    if (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled) {
        Rect warn{24, top_offset, config::kScreenWidth - 48.0f, 30.0f};
        renderer_.draw_rect(warn, pal.danger.with_alpha(0.92f), 10.0f);
        renderer_.draw_text(warn.x + 14, warn.y + 7,
                            "WARNING: Both VitaAutoLauncher & Return-to-Launcher detected! Remove one to prevent LiveArea freezes.",
                            13.0f, Color{1, 1, 1, 1}, TextAlign::Left, true);
        top_offset += 36.0f;
    }

    float bottom_limit = settings_.dock_on_top ? (config::kScreenHeight - 46.0f) : (config::kScreenHeight - 70.0f);
    float hero_h = (settings_.hero_style == HeroStyle::None) ? 56.0f
                 : (settings_.grid_rows == 1 ? 155.0f : 126.0f);

    Rect hero_rect{24.0f, top_offset, config::kScreenWidth - 48.0f, hero_h};
    render_hero(pal, hero_rect);

    Rect grid_rect{24.0f, hero_rect.y + hero_rect.h + 10.0f,
                   config::kScreenWidth - 48.0f,
                   std::max(120.0f, bottom_limit - (hero_rect.y + hero_rect.h + 10.0f))};
    render_grid_area(pal, grid_rect);

    render_dock(pal);
    if (settings_.corner_hints) render_corner_hints(pal);
}

void LauncherApp::render_status_bar(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    float y = settings_.dock_on_top ? (config::kScreenHeight - 42.0f) : 10.0f;

    // Left Status Pill: Display Name + Breadcrumb + Mode badges
    std::string crumb = config::kDisplayName;
    if (!session_.active_folder_id.empty()) {
        if (const auto* f = library_.find_folder(session_.active_folder_id)) {
            crumb += "  >  " + f->name;
        }
    }
    if (library_.using_mock_data) crumb += "  [MOCK]";
    if (edit_grid_mode_) crumb += "  [EDIT GRID]";

    float left_w = std::clamp(renderer_.measure_text(crumb, 14.0f, true) + 34.0f, 150.0f, 460.0f);
    Rect left_pill{24.0f, y, left_w, 30.0f};
    renderer_.draw_glass_panel(left_pill, pal.glass_tint, pal.glass_rim, 15.0f, settings_.surface_material);
    renderer_.draw_text(left_pill.x + 16.0f, left_pill.y + 7.0f, crumb, 14.0f, pal.text_primary, TextAlign::Left, true);

    // Right Status Pill: Surface badge + Wi-Fi + Battery % + Clock
    std::string surf = (settings_.surface_material == SurfaceMaterial::Glass) ? "GLASS" : "SOLID";
    std::string batt = std::to_string(tel.battery_percent) + "%";
    if (tel.battery_percent < 10 && static_cast<int>(anim_time_ * 3.0f) % 2 == 0) batt = "! " + batt;
    std::string right_txt = surf + "   " + (tel.wifi_connected ? "Wi-Fi" : "Offline") +
                            "   " + batt + "   " + tel.clock_text;
    float right_w = renderer_.measure_text(right_txt, 13.0f, true) + 34.0f;
    Rect right_pill{config::kScreenWidth - 24.0f - right_w, y, right_w, 30.0f};
    renderer_.draw_glass_panel(right_pill, pal.glass_tint, pal.glass_rim, 15.0f, settings_.surface_material);

    Color bat_col = (tel.battery_percent < 10) ? pal.danger : pal.text_primary;
    renderer_.draw_text(right_pill.x + 16.0f, right_pill.y + 8.0f, right_txt, 13.0f, bat_col, TextAlign::Left, true);
}

void LauncherApp::render_hero(const ThemePalette& pal, Rect area) {
    const auto* sel = selected_item();
    renderer_.draw_glass_panel(area, pal.glass_tint.with_alpha(pal.glass_tint.a * 0.85f),
                               pal.glass_rim, 18.0f, settings_.surface_material);
    if (!sel) {
        renderer_.draw_text(area.x + 24, area.y + area.h * 0.5f - 10,
                            "No titles found - enable Mock Mode in Settings to preview.",
                            16.0f, pal.text_secondary);
        return;
    }

    // Left hero cover thumbnail
    float thumb_sz = std::min(area.h - 24.0f, 104.0f);
    Rect thumb{area.x + 16.0f, area.y + (area.h - thumb_sz) * 0.5f, thumb_sz, thumb_sz};
    TextureId cov = get_texture(sel->cover_path);
    renderer_.draw_textured_rect(thumb, cov, {1, 1, 1, 1}, 14.0f);
    renderer_.draw_rect_outline(thumb, pal.glass_rim, 1.5f, 14.0f);

    // Title & platform badge
    float tx = thumb.x + thumb.w + 20.0f;
    float ty = area.y + 16.0f;
    std::string title_line = sel->title;
    if (sel->completed) title_line += "  [100%]";
    if (sel->favorite) title_line += "  *";
    renderer_.draw_text(tx, ty, title_line, 24.0f, pal.text_primary, TextAlign::Left, true);

    // Platform & glance bar pills
    float pill_y = ty + 34.0f;
    std::string plat_str = sel->is_folder ? "SMART FOLDER" : platform_short_name(sel->platform);
    float pw = renderer_.measure_text(plat_str, 12.0f, true) + 18.0f;
    renderer_.draw_rect({tx, pill_y, pw, 22.0f}, sel->accent_color.with_alpha(0.88f), 11.0f);
    renderer_.draw_text(tx + 9.0f, pill_y + 4.0f, plat_str, 12.0f, Color{1, 1, 1, 1}, TextAlign::Left, true);

    std::string meta = sel->subtitle;
    if (!sel->is_folder) {
        meta += "  |  " + format_playtime(sel->playtime_seconds);
        if (sel->trophies_total > 0) {
            meta += "  |  Trophies " + std::to_string(sel->trophies_earned) + "/" + std::to_string(sel->trophies_total);
        }
        if (!sel->release_year.empty()) meta += "  |  " + sel->release_year;
    }
    renderer_.draw_text(tx + pw + 12.0f, pill_y + 4.0f, meta, 13.0f, pal.text_secondary);

    if (area.h >= 110.0f && !sel->description.empty()) {
        std::string desc = sel->description;
        if (desc.size() > 92) desc = desc.substr(0, 89) + "...";
        renderer_.draw_text(tx, pill_y + 30.0f, desc, 13.0f, pal.text_secondary);
    }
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

    // Multi-row Grid (2..5 rows) with Page Mode
    const int rows = settings_.grid_rows;
    const int cols = (rows == 2 ? 5 : (rows == 3 ? 6 : 7));
    const int per_page = rows * cols;
    const int total = static_cast<int>(active_items_.size());
    const int total_pages = std::max(1, (total + per_page - 1) / per_page);
    const int cur_page = session_.selected_index / per_page;
    session_.page_index = cur_page;

    const float gap = (rows <= 2) ? 14.0f : 10.0f;
    const float page_dot_h = (total_pages > 1) ? 18.0f : 0.0f;
    const float avail_h = area.h - page_dot_h;
    const float cell_w = (area.w - gap * (cols - 1)) / cols;
    const float cell_h = (avail_h - gap * (rows - 1)) / rows;

    const int start_idx = cur_page * per_page;
    const int end_idx = std::min(total, start_idx + per_page);

    for (int i = start_idx; i < end_idx; ++i) {
        int local = i - start_idx;
        int r = local / cols;
        int c = local % cols;
        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        bool is_picked = (edit_grid_mode_ && i == edit_picked_index_);

        float scale = is_sel ? 1.045f : 1.0f;
        float w = cell_w * scale;
        float h = cell_h * scale;
        float cx = area.x + c * (cell_w + gap) + (cell_w - w) * 0.5f;
        float cy = area.y + r * (cell_h + gap) + (cell_h - h) * 0.5f;
        Rect tile{cx, cy, w, h};

        const auto& item = active_items_[static_cast<size_t>(i)];
        renderer_.draw_glass_panel(tile, pal.tile_bg, is_sel ? pal.accent_end : pal.tile_border,
                                   14.0f, settings_.surface_material);

        // Artwork inside tile
        float label_h = (rows <= 3) ? 24.0f : 18.0f;
        float pad = 7.0f;
        Rect art{tile.x + pad, tile.y + pad, tile.w - pad * 2.0f, std::max(24.0f, tile.h - label_h - pad * 1.5f)};
        renderer_.draw_textured_rect(art, get_texture(item.cover_path), {1, 1, 1, 1}, 10.0f);

        // Folder icon badge in corner
        if (item.is_folder) {
            Rect badge{art.x + 6, art.y + 6, 26, 26};
            renderer_.draw_rect(badge, item.accent_color, 8.0f);
            renderer_.draw_textured_rect({badge.x + 4, badge.y + 4, 18, 18}, get_icon("folder"));
        } else if (item.favorite) {
            Rect star{art.x + art.w - 22, art.y + 5, 17, 17};
            renderer_.draw_textured_rect(star, get_icon("star"), pal.warning);
        }

        // Title label
        std::string lbl = item.title;
        size_t max_chars = (rows <= 2) ? 16 : (rows == 3 ? 13 : 10);
        if (lbl.size() > max_chars) lbl = lbl.substr(0, max_chars - 2) + "..";
        renderer_.draw_text(tile.x + tile.w * 0.5f, tile.y + tile.h - label_h + 3.0f,
                            lbl, (rows <= 2) ? 13.0f : 11.0f, pal.text_primary, TextAlign::Center, is_sel);

        if (is_sel) {
            if (!cursor_initialized_) {
                cursor_x_ = tile.x; cursor_y_ = tile.y; cursor_w_ = tile.w; cursor_h_ = tile.h;
                cursor_initialized_ = true;
            } else {
                cursor_x_ = damp(cursor_x_, tile.x, 18.0f, 1.0f / 60.0f);
                cursor_y_ = damp(cursor_y_, tile.y, 18.0f, 1.0f / 60.0f);
                cursor_w_ = damp(cursor_w_, tile.w, 18.0f, 1.0f / 60.0f);
                cursor_h_ = damp(cursor_h_, tile.h, 18.0f, 1.0f / 60.0f);
            }
            Color cur_col = is_picked ? pal.warning : pal.accent_start;
            float pulse = 2.5f + 0.8f * std::sin(anim_time_ * 6.0f);
            renderer_.draw_rect_outline({cursor_x_ - 2, cursor_y_ - 2, cursor_w_ + 4, cursor_h_ + 4},
                                        cur_col, pulse, 15.0f);
        }
    }

    // Page indicator dots
    if (total_pages > 1) {
        float dot_y = area.y + area.h - 10.0f;
        float total_w = total_pages * 16.0f;
        float start_x = area.x + (area.w - total_w) * 0.5f;
        for (int p = 0; p < total_pages; ++p) {
            bool active = (p == cur_page);
            renderer_.draw_rect({start_x + p * 16.0f, dot_y, active ? 12.0f : 6.0f, 6.0f},
                                active ? pal.accent_start : pal.text_secondary.with_alpha(0.45f), 3.0f);
        }
    }
}

void LauncherApp::render_one_row_standard_or_carousel(const ThemePalette& pal, Rect area, bool carousel) {
    const int n = static_cast<int>(active_items_.size());
    const float base_w = carousel ? 148.0f : 138.0f;
    const float base_h = std::min(area.h - 24.0f, carousel ? 176.0f : 162.0f);
    const float spacing = base_w + 18.0f;

    float target_scroll = static_cast<float>(session_.selected_index);
    scroll_offset_ = damp(scroll_offset_, target_scroll, 14.0f, 1.0f / 60.0f);

    float center_x = area.x + area.w * 0.5f;
    float center_y = area.y + area.h * 0.5f;

    renderer_.push_clip(area);
    for (int i = 0; i < n; ++i) {
        float rel = static_cast<float>(i) - scroll_offset_;
        if (std::abs(rel) > 4.2f) continue;
        float dist = std::abs(rel);
        float scale = carousel ? std::max(0.76f, 1.15f - dist * 0.22f)
                               : (i == session_.selected_index ? 1.08f : 0.94f);
        float w = base_w * scale;
        float h = base_h * scale;
        float x = center_x + rel * spacing - w * 0.5f;
        float y = center_y - h * 0.5f + (carousel ? dist * 10.0f : 0.0f);

        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        const auto& item = active_items_[static_cast<size_t>(i)];
        Rect tile{x, y, w, h};
        renderer_.draw_glass_panel(tile, pal.tile_bg, is_sel ? pal.accent_end : pal.tile_border,
                                   16.0f, settings_.surface_material);
        renderer_.draw_textured_rect({x + 8, y + 8, w - 16, h - 38}, get_texture(item.cover_path), {1, 1, 1, 1}, 12.0f);
        renderer_.draw_text(x + w * 0.5f, y + h - 24, item.title.substr(0, 15), 13.0f,
                            pal.text_primary, TextAlign::Center, is_sel);
        if (is_sel) {
            renderer_.draw_rect_outline({x - 2, y - 2, w + 4, h + 4}, pal.accent_start, 3.0f, 18.0f);
        }
    }
    renderer_.pop_clip();
}

void LauncherApp::render_one_row_coverflow(const ThemePalette& pal, Rect area) {
    const int n = static_cast<int>(active_items_.size());
    scroll_offset_ = damp(scroll_offset_, static_cast<float>(session_.selected_index), 14.0f, 1.0f / 60.0f);

    float cx = area.x + area.w * 0.5f;
    float cy = area.y + area.h * 0.5f - 8.0f;
    float card_w = 166.0f;
    float card_h = std::min(area.h - 32.0f, 178.0f);

    // Draw outer tiles first so the center tile sits cleanly in front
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

        float x_center = cx + rel * 124.0f + side * 24.0f;
        float w = card_w * (1.0f - tilt * 0.55f);
        float h = card_h * std::max(0.75f, 1.0f - dist * 0.09f);
        float pinch = tilt * 22.0f;

        Vec2 pts[4];
        if (rel < -0.05f) {
            pts[0] = {x_center - w * 0.5f, cy - h * 0.5f};
            pts[1] = {x_center + w * 0.5f, cy - h * 0.5f + pinch};
            pts[2] = {x_center + w * 0.5f, cy + h * 0.5f - pinch};
            pts[3] = {x_center - w * 0.5f, cy + h * 0.5f};
        } else if (rel > 0.05f) {
            pts[0] = {x_center - w * 0.5f, cy - h * 0.5f + pinch};
            pts[1] = {x_center + w * 0.5f, cy - h * 0.5f};
            pts[2] = {x_center + w * 0.5f, cy + h * 0.5f};
            pts[3] = {x_center - w * 0.5f, cy + h * 0.5f - pinch};
        } else {
            pts[0] = {x_center - w * 0.5f, cy - h * 0.5f};
            pts[1] = {x_center + w * 0.5f, cy - h * 0.5f};
            pts[2] = {x_center + w * 0.5f, cy + h * 0.5f};
            pts[3] = {x_center - w * 0.5f, cy + h * 0.5f};
        }

        const auto& item = active_items_[static_cast<size_t>(i)];
        float shade = std::max(0.55f, 1.0f - dist * 0.16f);
        renderer_.draw_quad_perspective(pts, get_texture(item.cover_path), {shade, shade, shade, 1.0f});
        if (!focus_on_dock_ && i == session_.selected_index) {
            renderer_.draw_rect_outline({pts[0].x - 3, pts[0].y - 3, w + 6, h + 6}, pal.accent_start, 3.0f, 10.0f);
            renderer_.draw_text(x_center, cy + h * 0.5f + 8.0f, item.title, 15.0f,
                                pal.text_primary, TextAlign::Center, true);
        }
    }
    renderer_.pop_clip();
}

void LauncherApp::render_one_row_docket(const ThemePalette& pal, Rect area) {
    // Cocoon 3.12 XMB-inspired Docket: horizontal Home row across the top + downward folder items!
    const int n = static_cast<int>(active_items_.size());
    scroll_offset_ = damp(scroll_offset_, static_cast<float>(session_.selected_index), 14.0f, 1.0f / 60.0f);

    const float row_y = area.y + 8.0f;
    const float tile_sz = 82.0f;
    const float spacing = 104.0f;
    const float anchor_x = area.x + 150.0f;

    renderer_.push_clip(area);
    for (int i = 0; i < n; ++i) {
        float rel = static_cast<float>(i) - scroll_offset_;
        float x = anchor_x + rel * spacing - tile_sz * 0.5f;
        if (x + tile_sz < area.x - 20 || x > area.x + area.w + 20) continue;

        bool is_sel = (!focus_on_dock_ && i == session_.selected_index);
        float sz = is_sel ? (tile_sz * 1.12f) : tile_sz;
        float tx = x - (sz - tile_sz) * 0.5f;
        float ty = row_y - (sz - tile_sz) * 0.35f;

        const auto& item = active_items_[static_cast<size_t>(i)];
        renderer_.draw_glass_panel({tx, ty, sz, sz}, pal.tile_bg,
                                   is_sel ? pal.accent_end : pal.tile_border, 16.0f, settings_.surface_material);
        renderer_.draw_textured_rect({tx + 8, ty + 8, sz - 16, sz - 16},
                                     get_texture(item.cover_path), {1, 1, 1, 1}, 12.0f);
        if (is_sel && !session_.docket_expanded) {
            renderer_.draw_rect_outline({tx - 2, ty - 2, sz + 4, sz + 4}, pal.accent_start, 3.0f, 18.0f);
        }
        renderer_.draw_text(tx + sz * 0.5f, ty + sz + 5.0f, item.title.substr(0, 12),
                            12.0f, is_sel ? pal.text_primary : pal.text_secondary, TextAlign::Center, is_sel);
    }

    // Downward expanded folder column underneath the active Docket column!
    const auto& cur = active_items_[static_cast<size_t>(session_.selected_index)];
    if (cur.is_folder) {
        auto sub = library_.items_in_folder(cur.folder_id);
        float list_y = row_y + tile_sz + 32.0f;
        float list_x = anchor_x - 42.0f;
        float row_h = 40.0f;
        int visible = std::min(static_cast<int>(sub.size()), 3);
        int start = std::max(0, session_.docket_sub_index - 1);
        if (start + visible > static_cast<int>(sub.size())) {
            start = std::max(0, static_cast<int>(sub.size()) - visible);
        }

        for (int k = 0; k < visible; ++k) {
            int idx = start + k;
            const auto* g = sub[static_cast<size_t>(idx)];
            bool active = (session_.docket_expanded && idx == session_.docket_sub_index);
            Rect r{list_x, list_y + k * (row_h + 6.0f), 460.0f, row_h};
            renderer_.draw_glass_panel(r, active ? pal.accent_start.with_alpha(0.32f) : pal.glass_tint,
                                       active ? pal.accent_end : pal.tile_border, 12.0f, settings_.surface_material);
            renderer_.draw_textured_rect({r.x + 6, r.y + 5, 30, 30}, get_texture(g->cover_path), {1, 1, 1, 1}, 6.0f);
            renderer_.draw_text(r.x + 46, r.y + 10, g->title, 14.0f, pal.text_primary, TextAlign::Left, active);
            renderer_.draw_text(r.x + r.w - 14, r.y + 12, format_playtime(g->playtime_seconds),
                                12.0f, pal.text_secondary, TextAlign::Right);
        }
        if (!session_.docket_expanded && !sub.empty()) {
            renderer_.draw_text(list_x + 476.0f, list_y + 12.0f, "Press Down to expand folder",
                                12.0f, pal.text_secondary);
        }
    }
    renderer_.pop_clip();
}

void LauncherApp::render_dock(const ThemePalette& pal) {
    float y = settings_.dock_on_top ? 10.0f : (config::kScreenHeight - 60.0f);
    Rect dock{config::kScreenWidth * 0.5f - 170.0f, y, 340.0f, 50.0f};
    renderer_.draw_glass_panel(dock, pal.glass_tint, pal.glass_rim, 25.0f, settings_.surface_material);

    static constexpr const char* kIcons[5] = {"apps", "star", "gamepad", "info", "settings"};
    static constexpr const char* kLabels[5] = {"Apps", "Favs", "Zoom", "Blur", "Settings"};

    float slot_w = dock.w / 5.0f;
    for (int i = 0; i < 5; ++i) {
        bool sel = (focus_on_dock_ && dock_index_ == i);
        float cx = dock.x + i * slot_w + slot_w * 0.5f;
        float cy = dock.y + dock.h * 0.5f;
        if (sel) {
            renderer_.draw_rect({cx - 26, cy - 20, 52, 40}, pal.accent_start.with_alpha(0.88f), 14.0f);
        }
        renderer_.draw_textured_rect({cx - 12, cy - 12, 24, 24}, get_icon(kIcons[i]),
                                     sel ? Color{1, 1, 1, 1} : pal.text_primary);
        if (sel) {
            float tip_y = settings_.dock_on_top ? (dock.y + dock.h + 4.0f) : (dock.y - 20.0f);
            renderer_.draw_text(cx, tip_y, kLabels[i], 12.0f, pal.text_primary, TextAlign::Center, true);
        }
    }
}

void LauncherApp::render_corner_hints(const ThemePalette& pal) {
    SystemTelemetry tel = platform_.telemetry();
    const char* ok = tel.enter_is_circle ? "[O] Open" : "[X] Open";
    const char* back = tel.enter_is_circle ? "[X] Back" : "[O] Back";
    float y = settings_.dock_on_top ? (config::kScreenHeight - 20.0f) : (config::kScreenHeight - 22.0f);
    std::string left = std::string(ok) + "   " + back + "   [Sq] Info   [Tr] Menu";
    std::string right = "[L/R] Zoom   [Select] Glass/Solid   [Start] Menu";
    renderer_.draw_text(26.0f, y, left, 11.5f, pal.text_secondary);
    renderer_.draw_text(config::kScreenWidth - 26.0f, y, right, 11.5f, pal.text_secondary, TextAlign::Right);
}

void LauncherApp::render_game_info_overlay(const ThemePalette& pal) {
    const auto* sel = selected_item();
    if (!sel) return;

    Rect full{0, 0, static_cast<float>(config::kScreenWidth), static_cast<float>(config::kScreenHeight)};
    renderer_.draw_rect(full, Color{0, 0, 0, 0.56f});
    renderer_.draw_textured_rect(full, get_texture(sel->hero_path), {1, 1, 1, 0.80f});
    renderer_.draw_gradient_rect(full, Color{0, 0, 0, 0.15f}, Color{0, 0, 0, 0.88f});

    // Top bar
    Rect top_pill{28, 22, 340, 34};
    renderer_.draw_glass_panel(top_pill, pal.glass_tint, pal.glass_rim, 17.0f, settings_.surface_material);
    renderer_.draw_text(top_pill.x + 16, top_pill.y + 8,
                        std::string("Single-Screen Game Info  |  ") + platform_short_name(sel->platform),
                        13.0f, pal.text_primary, TextAlign::Left, true);

    if (!game_info_tabs_open_) {
        // Cocoon 3.12 clean art-first screen: press Confirm to launch, Square to expand info tabs!
        Rect card{44, 344, 872, 166};
        renderer_.draw_glass_panel(card, pal.glass_tint, pal.glass_rim, 22.0f, settings_.surface_material);
        renderer_.draw_textured_rect({card.x + 20, card.y + 20, 126, 126},
                                     get_texture(sel->cover_path), {1, 1, 1, 1}, 16.0f);
        renderer_.draw_text(card.x + 168, card.y + 24, sel->title, 28.0f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(card.x + 168, card.y + 62,
                            sel->subtitle + "   |   " + format_playtime(sel->playtime_seconds) +
                            "   |   " + (sel->genre.empty() ? "Game" : sel->genre),
                            14.0f, pal.text_secondary);
        renderer_.draw_text(card.x + 168, card.y + 92, sel->description.substr(0, 84), 14.0f, pal.text_primary);

        Rect play_btn{card.x + 168, card.y + 120, 180, 32};
        renderer_.draw_rect(play_btn, pal.accent_start, 16.0f);
        renderer_.draw_text(play_btn.x + 90, play_btn.y + 8, "Confirm: Launch", 13.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
        renderer_.draw_text(play_btn.x + 196, play_btn.y + 8, "Square / I: Open Info Tabs   |   Cancel: Back",
                            13.0f, pal.text_secondary);
        return;
    }

    // Expanded 4-tab Single-Screen Info Card
    Rect modal{44, 72, 872, 434};
    renderer_.draw_glass_panel(modal, pal.glass_tint, pal.glass_rim, 22.0f, settings_.surface_material);

    static constexpr const char* kTabs[4] = {"Game Info", "Media", "Achievements", "Activity Log"};
    float tab_w = 190.0f;
    for (int t = 0; t < 4; ++t) {
        bool active = (t == game_info_tab_);
        Rect tr{modal.x + 24.0f + t * (tab_w + 10.0f), modal.y + 20.0f, tab_w, 34.0f};
        renderer_.draw_rect(tr, active ? pal.accent_start : pal.tile_bg, 17.0f);
        renderer_.draw_text(tr.x + tr.w * 0.5f, tr.y + 9.0f, kTabs[t], 13.5f,
                            active ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Center, active);
    }

    Rect body{modal.x + 24, modal.y + 72, modal.w - 48, modal.h - 122};
    if (game_info_tab_ == 0) {
        renderer_.draw_textured_rect({body.x, body.y, 160, 160}, get_texture(sel->cover_path), {1, 1, 1, 1}, 16.0f);
        renderer_.draw_text(body.x + 184, body.y + 6, sel->title, 26.0f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(body.x + 184, body.y + 44, "Platform: " + std::string(platform_short_name(sel->platform)) +
                            "   |   Title ID: " + (sel->title_id.empty() ? "N/A" : sel->title_id), 14.0f, pal.text_secondary);
        renderer_.draw_text(body.x + 184, body.y + 74, "Genre: " + (sel->genre.empty() ? "Unknown" : sel->genre) +
                            "   |   Release: " + (sel->release_year.empty() ? "N/A" : sel->release_year), 14.0f, pal.text_secondary);
        renderer_.draw_text(body.x + 184, body.y + 108, sel->description, 14.0f, pal.text_primary);
        if (!sel->rom_path.empty()) {
            renderer_.draw_text(body.x + 184, body.y + 144, "ROM: " + sel->rom_path, 12.5f, pal.text_secondary);
        }
    } else if (game_info_tab_ == 1) {
        renderer_.draw_text(body.x, body.y, "Screenshots & Media (PS Vita ux0:picture/SCREENSHOT/)", 16.0f, pal.text_primary, TextAlign::Left, true);
        for (int s = 0; s < 3; ++s) {
            Rect shot{body.x + s * 276.0f, body.y + 38.0f, 260.0f, 152.0f};
            renderer_.draw_textured_rect(shot, get_texture(sel->hero_path), {1, 1, 1, 0.92f}, 12.0f);
            renderer_.draw_rect_outline(shot, pal.glass_rim, 1.5f, 12.0f);
            renderer_.draw_text(shot.x + 10, shot.y + shot.h - 24, "Placeholder Capture #" + std::to_string(s + 1),
                                12.0f, Color{1, 1, 1, 1});
        }
    } else if (game_info_tab_ == 2) {
        renderer_.draw_text(body.x, body.y, "PS Vita Trophies & RetroAchievements", 16.0f, pal.text_primary, TextAlign::Left, true);
        float pct = (sel->trophies_total > 0)
            ? static_cast<float>(sel->trophies_earned) / sel->trophies_total : 0.0f;
        renderer_.draw_text(body.x, body.y + 38,
                            "Unlocked: " + std::to_string(sel->trophies_earned) + " / " + std::to_string(sel->trophies_total) +
                            " (" + std::to_string(static_cast<int>(pct * 100)) + "%)",
                            15.0f, pal.text_primary);
        Rect bar_bg{body.x, body.y + 68, 520, 18};
        renderer_.draw_rect(bar_bg, pal.tile_bg, 9.0f);
        renderer_.draw_rect({bar_bg.x, bar_bg.y, bar_bg.w * pct, bar_bg.h}, pal.accent_start, 9.0f);
        renderer_.draw_text(body.x, body.y + 104,
                            "Milestone 4 will read ur0:user/00/trophy/db/trophy_local.db directly on Vita.",
                            13.0f, pal.text_secondary);
    } else {
        renderer_.draw_text(body.x, body.y, "Activity Log & Weekly Playtime", 16.0f, pal.text_primary, TextAlign::Left, true);
        renderer_.draw_text(body.x, body.y + 34, "Total Playtime: " + format_playtime(sel->playtime_seconds),
                            15.0f, pal.accent_end, TextAlign::Left, true);
        const char* days[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        const float heights[7] = {0.35f, 0.55f, 0.25f, 0.80f, 0.65f, 0.95f, 0.50f};
        for (int d = 0; d < 7; ++d) {
            float bh = heights[d] * 130.0f;
            float bx = body.x + 24.0f + d * 88.0f;
            renderer_.draw_rect({bx, body.y + 210.0f - bh, 42.0f, bh}, pal.accent_start, 8.0f);
            renderer_.draw_text(bx + 21.0f, body.y + 218.0f, days[d], 12.0f, pal.text_secondary, TextAlign::Center);
        }
    }

    renderer_.draw_text(modal.x + 24, modal.y + modal.h - 32,
                        "Confirm: Launch   |   L/R or Left/Right: Switch Tabs   |   Cancel: Back",
                        12.5f, pal.text_secondary);
}

void LauncherApp::render_start_menu(const ThemePalette& pal) {
    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, 0.45f});
    Rect panel{300, 110, 360, 324};
    renderer_.draw_glass_panel(panel, pal.glass_tint, pal.glass_rim, 20.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 24, panel.y + 20, std::string(config::kDisplayName) + " Start Menu",
                        18.0f, pal.text_primary, TextAlign::Left, true);

    static constexpr const char* kOpts[6] = {
        "Edit Grid (Move / Reflow Tiles)",
        "Zoom Grid Rows",
        "Switch 1-Row Mode (Docket / CoverFlow)",
        "Blur Shader Proof-of-Concept",
        "Settings",
        "Rescan Library",
    };
    for (int i = 0; i < 6; ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 18, panel.y + 60 + i * 40.0f, panel.w - 36, 34};
        if (sel) renderer_.draw_rect(r, pal.accent_start, 10.0f);
        renderer_.draw_text(r.x + 14, r.y + 8, kOpts[i], 14.0f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, sel);
    }
}

void LauncherApp::render_item_menu(const ThemePalette& pal) {
    const auto* item = selected_item();
    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, 0.45f});
    Rect panel{310, 150, 340, 240};
    renderer_.draw_glass_panel(panel, pal.glass_tint, pal.glass_rim, 20.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 22, panel.y + 18, item ? item->title : "Item Actions",
                        16.0f, pal.text_primary, TextAlign::Left, true);

    const char* opts[4] = {"Launch Now", "Show Game Info", "Toggle Favorite", "Move Tile (Edit Grid)"};
    for (int i = 0; i < 4; ++i) {
        bool sel = (i == menu_cursor_);
        Rect r{panel.x + 18, panel.y + 56 + i * 42.0f, panel.w - 36, 34};
        if (sel) renderer_.draw_rect(r, pal.accent_start, 10.0f);
        renderer_.draw_text(r.x + 14, r.y + 8, opts[i], 14.0f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, sel);
    }
}

void LauncherApp::render_settings_overlay(const ThemePalette& pal) {
    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, 0.50f});
    Rect panel{76, 42, 808, 460};
    renderer_.draw_glass_panel(panel, pal.glass_tint, pal.glass_rim, 22.0f, settings_.surface_material);

    renderer_.draw_text(panel.x + 26, panel.y + 18, std::string(config::kDisplayName) + " Settings",
                        20.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(panel.x + panel.w - 26, panel.y + 22,
                        std::string("Renderer: ") + renderer_.backend_name(),
                        12.0f, pal.text_secondary, TextAlign::Right);

    struct Row { std::string label; std::string value; };
    std::vector<Row> rows = {
        {"Theme Mode", theme_mode_name(settings_.theme_mode)},
        {"Accent Color", kAccentPresets[static_cast<size_t>(settings_.accent_index)].name},
        {"Surface Material", settings_.surface_material == SurfaceMaterial::Glass ? "GLASS (Low-Res Cached Blur)" : "SOLID (Performance)"},
        {"Grid Rows (Zoom)", std::to_string(settings_.grid_rows) + (settings_.grid_rows == 1 ? " Row" : " Rows")},
        {"One-Row Layout Style", one_row_style_name(settings_.one_row_style)},
        {"Hero Display Style", hero_style_name(settings_.hero_style)},
        {"Dock Position", settings_.dock_on_top ? "Top of Screen" : "Bottom of Screen"},
        {"Game Tile Press Action", settings_.show_info_before_launch ? "Show Info First" : "Launch Directly"},
        {"Mock Mode (Fake Library + Sim Launch)", settings_.mock_mode ? "ON" : "OFF"},
        {"UI Sound Effects (Placeholder WAV)", settings_.sound_enabled ? "ON" : "OFF"},
        {"Open Blur Shader Proof-of-Concept", "Press Confirm ->"},
    };

    for (size_t i = 0; i < rows.size(); ++i) {
        bool sel = (static_cast<int>(i) == settings_cursor_);
        Rect r{panel.x + 22, panel.y + 56 + static_cast<float>(i) * 32.0f, panel.w - 44, 29};
        if (sel) renderer_.draw_rect(r, pal.accent_start.with_alpha(0.88f), 10.0f);
        renderer_.draw_text(r.x + 14, r.y + 6, rows[i].label, 13.5f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, sel);
        renderer_.draw_text(r.x + r.w - 14, r.y + 6, rows[i].value, 13.5f,
                            sel ? Color{1, 1, 1, 1} : pal.accent_end, TextAlign::Right, sel);
    }

    // Return-plugin mutual exclusion status footer
    Color rp_col = (return_plugin_status_ == ReturnPluginStatus::ConflictBothInstalled)
        ? pal.danger : pal.text_secondary;
    renderer_.draw_text(panel.x + 24, panel.y + panel.h - 32,
                        std::string("Auto-Return Plugin: ") + return_plugin_status_label(return_plugin_status_),
                        12.5f, rp_col, TextAlign::Left, true);
}

void LauncherApp::render_app_drawer(const ThemePalette& pal) {
    renderer_.draw_rect({0, 0, 960, 544}, Color{0, 0, 0, 0.50f});
    Rect panel{110, 52, 740, 440};
    renderer_.draw_glass_panel(panel, pal.glass_tint, pal.glass_rim, 22.0f, settings_.surface_material);
    renderer_.draw_text(panel.x + 24, panel.y + 18,
                        "App Drawer - All Titles (" + std::to_string(library_.games.size()) + ")",
                        18.0f, pal.text_primary, TextAlign::Left, true);

    int total = static_cast<int>(library_.games.size());
    int visible = std::min(total, 8);
    int start = std::max(0, drawer_cursor_ - 3);
    if (start + visible > total) start = std::max(0, total - visible);

    for (int k = 0; k < visible; ++k) {
        int idx = start + k;
        const auto& g = library_.games[static_cast<size_t>(idx)];
        bool sel = (idx == drawer_cursor_);
        Rect r{panel.x + 20, panel.y + 58 + k * 44.0f, panel.w - 40, 38};
        if (sel) renderer_.draw_rect(r, pal.accent_start.with_alpha(0.88f), 10.0f);
        renderer_.draw_textured_rect({r.x + 8, r.y + 5, 28, 28}, get_texture(g.cover_path), {1, 1, 1, 1}, 6.0f);
        renderer_.draw_text(r.x + 46, r.y + 10, g.title, 14.0f,
                            sel ? Color{1, 1, 1, 1} : pal.text_primary, TextAlign::Left, sel);
        renderer_.draw_text(r.x + r.w - 14, r.y + 10, platform_short_name(g.platform), 12.5f,
                            sel ? Color{1, 1, 1, 1} : pal.text_secondary, TextAlign::Right);
    }
}

void LauncherApp::render_blur_poc(const ThemePalette& pal) {
    // Dedicated Milestone 1 Proof-of-Concept screen comparing cached low-res Kawase GLASS vs SOLID!
    Rect header{28, 18, 904, 54};
    renderer_.draw_glass_panel(header, pal.glass_tint, pal.glass_rim, 18.0f, settings_.surface_material);
    renderer_.draw_text(header.x + 20, header.y + 10,
                        std::string(config::kDisplayName) + " - Blur Shader Proof-of-Concept (Cached 240x136 Kawase)",
                        17.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(header.x + 20, header.y + 32,
                        std::string("Backend: ") + renderer_.backend_name() +
                        "   |   Blur Passes Executed: " + std::to_string(blur_recompute_count_),
                        12.0f, pal.text_secondary);

    // Side-by-side comparison cards over vibrant striped/orb backdrop
    Rect left_card{44, 104, 418, 332};
    renderer_.draw_glass_panel(left_card, pal.glass_tint, pal.glass_rim, 22.0f, SurfaceMaterial::Glass);
    renderer_.draw_text(left_card.x + 22, left_card.y + 22, "GLASS Surface (Cached 240x136 Blur)",
                        16.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(left_card.x + 22, left_card.y + 52,
                        renderer_.supports_gpu_blur()
                            ? "Status: ACTIVE (2-pass Kawase blur shader)"
                            : "Status: Waiting for .gxp (run tools/compile_shaders.sh)",
                        13.0f, renderer_.supports_gpu_blur() ? pal.success : pal.warning, TextAlign::Left, true);
    renderer_.draw_text(left_card.x + 22, left_card.y + 84,
                        "Samples the 1/4-res blurred backdrop target", 13.0f, pal.text_primary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 106,
                        "with edge refraction + bright rim highlight.", 13.0f, pal.text_primary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 138,
                        "In Home UI, blur only recomputes when the", 13.0f, pal.text_secondary);
    renderer_.draw_text(left_card.x + 22, left_card.y + 160,
                        "hero image or theme changes (zero idle cost).", 13.0f, pal.text_secondary);

    Rect right_card{498, 104, 418, 332};
    renderer_.draw_glass_panel(right_card, pal.glass_tint, pal.glass_rim, 22.0f, SurfaceMaterial::Solid);
    renderer_.draw_text(right_card.x + 22, right_card.y + 22, "SOLID Surface (Performance Option)",
                        16.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(right_card.x + 22, right_card.y + 52,
                        "Status: Zero blur pass / zero FBO switch", 13.0f, pal.accent_end, TextAlign::Left, true);
    renderer_.draw_text(right_card.x + 22, right_card.y + 84,
                        "Always available as a fast performance mode", 13.0f, pal.text_primary);
    renderer_.draw_text(right_card.x + 22, right_card.y + 106,
                        "and clean fallback before .gxp compilation.", 13.0f, pal.text_primary);

    Rect footer{28, 466, 904, 52};
    renderer_.draw_glass_panel(footer, pal.glass_tint, pal.glass_rim, 16.0f, settings_.surface_material);
    renderer_.draw_text(footer.x + 20, footer.y + 17,
                        "Confirm / Select: Toggle Global Surface   |   Left/Right: Cycle Theme (Dark/Light/OLED)   |   Cancel: Return to Home",
                        13.0f, pal.text_primary, TextAlign::Left, true);
}

void LauncherApp::render_mock_running(const ThemePalette& pal) {
    renderer_.draw_rect({0, 0, 960, 544}, Color{0.04f, 0.05f, 0.09f, 0.94f});
    Rect card{140, 110, 680, 324};
    renderer_.draw_glass_panel(card, pal.glass_tint, pal.accent_end, 24.0f, settings_.surface_material);

    renderer_.draw_textured_rect({card.x + 28, card.y + 34, 130, 130},
                                 get_texture(mock_running_item_.cover_path), {1, 1, 1, 1}, 18.0f);
    renderer_.draw_text(card.x + 180, card.y + 36, "MOCK LAUNCH — SIMULATED GAME",
                        13.0f, pal.accent_end, TextAlign::Left, true);
    renderer_.draw_text(card.x + 180, card.y + 62, mock_running_item_.title,
                        26.0f, pal.text_primary, TextAlign::Left, true);
    renderer_.draw_text(card.x + 180, card.y + 102,
                        "Platform: " + std::string(platform_short_name(mock_running_item_.platform)) +
                        "   |   Elapsed: " + std::to_string(static_cast<int>(mock_elapsed_sec_)) + "s",
                        14.0f, pal.text_secondary);
    renderer_.draw_text(card.x + 28, card.y + 190, "Saved state.ini before launch. Launch URI:", 13.0f, pal.text_secondary);
    renderer_.draw_rect({card.x + 28, card.y + 214, card.w - 56, 36}, pal.tile_bg, 10.0f);
    renderer_.draw_text(card.x + 40, card.y + 224, mock_launch_uri_.substr(0, 74), 12.5f, pal.text_primary);

    Rect ret_btn{card.x + 190, card.y + 268, 300, 38};
    renderer_.draw_rect(ret_btn, pal.accent_start, 19.0f);
    renderer_.draw_text(ret_btn.x + 150, ret_btn.y + 10, "Press Confirm or Cancel to Return",
                        14.0f, Color{1, 1, 1, 1}, TextAlign::Center, true);
}

void LauncherApp::render_toast(const ThemePalette& pal) {
    if (toast_timer_ <= 0.0f || toast_msg_.empty()) return;
    float alpha = std::min(1.0f, toast_timer_ * 1.5f);
    float w = std::clamp(renderer_.measure_text(toast_msg_, 13.0f, true) + 36.0f, 180.0f, 680.0f);
    Rect r{config::kScreenWidth * 0.5f - w * 0.5f, 52.0f, w, 30.0f};
    renderer_.draw_rect(r, pal.card_bg.with_alpha(0.94f * alpha), 15.0f);
    renderer_.draw_rect_outline(r, pal.accent_start.with_alpha(alpha), 1.5f, 15.0f);
    renderer_.draw_text(r.x + r.w * 0.5f, r.y + 7.5f, toast_msg_, 13.0f,
                        pal.text_primary.with_alpha(alpha), TextAlign::Center, true);
}

}  // namespace cocoon
