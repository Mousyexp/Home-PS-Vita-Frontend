#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "core/types.hpp"
#include "data/library.hpp"
#include "platform/platform.hpp"
#include "render/renderer.hpp"
#include "ui/theme.hpp"

namespace cocoon {

enum class AppOverlay {
    None,
    GameInfo,
    StartMenu,
    ItemMenu,
    Settings,
    AppDrawer,
    BlurPoc,
    MockRunningGame,
};

struct StartupOptions {
    bool start_in_blur_poc = false;
    bool force_mock_mode = false;
    int force_grid_rows = 0;         // 0 = use saved/default
    int force_one_row_style = -1;    // -1 = use saved/default
    int force_overlay = -1;          // -1 = None
    int force_surface = -1;          // -1 = saved/default, 0=Glass, 1=Solid
    int force_theme = -1;            // -1 = saved/default, 0=Dark, 1=Light, 2=Oled
    std::string screenshot_path;
    int screenshot_after_frames = 0;
};

class LauncherApp {
public:
    LauncherApp(IPlatform& platform, IRenderer& renderer);
    ~LauncherApp();

    bool init(const StartupOptions& opts);
    void shutdown();
    bool tick_and_render(float dt_sec);

private:
    const std::vector<GameItem>& current_items() const;
    std::vector<GameItem>& current_items_mut();
    const GameItem* selected_item() const;
    TextureId get_texture(const std::string& path);
    TextureId get_icon(const std::string& name);

    void rebuild_active_list();
    void restore_selection_from_state();
    void sync_state_from_selection();
    void persist_state();

    void handle_input(const InputState& in, float dt_sec);
    void handle_home_input(const InputState& in);
    void handle_game_info_input(const InputState& in);
    void handle_start_menu_input(const InputState& in);
    void handle_item_menu_input(const InputState& in);
    void handle_settings_input(const InputState& in);
    void handle_app_drawer_input(const InputState& in);
    void handle_blur_poc_input(const InputState& in);
    void handle_mock_running_input(const InputState& in);

    void activate_selected_item(bool bypass_info);
    void launch_item(const GameItem& item);
    void enter_folder(const std::string& folder_id);
    void exit_folder();
    void cycle_zoom(int delta);

    void render_backdrop(const ThemePalette& pal, bool for_blur_capture);
    void render_home(const ThemePalette& pal);
    void render_status_bar(const ThemePalette& pal);
    void render_hero(const ThemePalette& pal, Rect area);
    void render_grid_area(const ThemePalette& pal, Rect area);
    void render_one_row_standard_or_carousel(const ThemePalette& pal, Rect area, bool carousel);
    void render_one_row_coverflow(const ThemePalette& pal, Rect area);
    void render_one_row_docket(const ThemePalette& pal, Rect area);
    void render_dock(const ThemePalette& pal);
    void render_corner_hints(const ThemePalette& pal);

    void render_game_info_overlay(const ThemePalette& pal);
    void render_start_menu(const ThemePalette& pal);
    void render_item_menu(const ThemePalette& pal);
    void render_settings_overlay(const ThemePalette& pal);
    void render_app_drawer(const ThemePalette& pal);
    void render_blur_poc(const ThemePalette& pal);
    void render_mock_running(const ThemePalette& pal);
    void render_toast(const ThemePalette& pal);

    IPlatform& platform_;
    IRenderer& renderer_;
    StartupOptions startup_opts_{};

    LauncherSettings settings_{};
    SavedSessionState session_{};
    ReturnPluginStatus return_plugin_status_ = ReturnPluginStatus::None;
    LibraryData library_{};
    std::vector<GameItem> active_items_;

    AppOverlay overlay_ = AppOverlay::None;
    bool focus_on_dock_ = false;
    int dock_index_ = 0;

    bool edit_grid_mode_ = false;
    int edit_picked_index_ = -1;
    std::vector<GameItem> edit_undo_snapshot_;

    int game_info_tab_ = 0;          // 0=Info, 1=Media, 2=Achievements, 3=Activity
    bool game_info_tabs_open_ = false;
    int menu_cursor_ = 0;
    int settings_cursor_ = 0;
    int drawer_cursor_ = 0;

    // Animated UI state (spring/lerp)
    float anim_time_ = 0.0f;
    float cursor_x_ = 0.0f;
    float cursor_y_ = 0.0f;
    float cursor_w_ = 0.0f;
    float cursor_h_ = 0.0f;
    bool cursor_initialized_ = false;
    float scroll_offset_ = 0.0f;

    // Low-res cached blur state
    bool blur_dirty_ = true;
    std::string last_blur_hero_path_;
    ThemeMode last_blur_theme_ = ThemeMode::Dark;
    int last_blur_accent_ = -1;
    int blur_recompute_count_ = 0;

    // Mock launch/return state
    GameItem mock_running_item_{};
    std::string mock_launch_uri_;
    float mock_elapsed_sec_ = 0.0f;

    // Status toast
    std::string toast_msg_;
    float toast_timer_ = 0.0f;

    int frame_count_ = 0;
    bool screenshot_taken_ = false;

    std::unordered_map<std::string, TextureId> tex_cache_;
};

}  // namespace cocoon
