#pragma once

#include <string>
#include <thread>
#include <atomic>
#include <unordered_map>
#include <vector>

#include "core/types.hpp"
#include "data/custom_folders.hpp"
#include "data/library.hpp"
#include "data/player_overrides.hpp"
#include "data/presets.hpp"
#include "data/rom_scanner.hpp"
#include "data/trophy_reader.hpp"
#include "data/user_meta.hpp"
#include "net/scraper.hpp"
#include "net/silk_pod.hpp"
#include "platform/platform.hpp"
#include "render/async_image_loader.hpp"
#include "render/renderer.hpp"
#include "theme/theme_loader.hpp"
#include "ui/theme.hpp"
#include "ui/home_layout.hpp"
#include "ui/categories.hpp"
#include "ui/window_layer.hpp"

#include <array>
#include <unordered_set>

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
    Presets,
    LogPod,
    PicnicPod,
    QuickSettings,
    Search,
    PlayerPicker,
    ScanSettings,
    Diagnostics,
    SilkPod,
    Scrape,
    Widgets,
};

struct StartupOptions {
    bool start_in_blur_poc = false;
    bool force_mock_mode = false;
    int force_grid_rows = 0;         // 0 = use saved/default
    int force_one_row_style = -1;    // -1 = use saved/default
    int force_overlay = -1;          // -1 = None
    int force_info_tab = -1;         // -1 = collapsed Cocoon hero+sheet, 0..3 = expanded tab
    int force_surface = -1;          // -1 = saved/default, 0=Glass, 1=Solid
    int force_theme = -1;            // -1 = saved/default, 0=Dark, 1=Light, 2=Oled
    bool force_splash_screen = false;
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
    struct TileHitBox {
        Rect rect;
        int item_index = 0;
    };

    const std::vector<GameItem>& current_items() const;
    std::vector<GameItem>& current_items_mut();
    const GameItem* selected_item() const;

    void draw_keys(float x,float y,std::string text,float size,Color ink,TextAlign align=TextAlign::Left,bool bold=false);
    void preload_core_assets();
    void render_splash_frame(const std::string& status_msg, float progress = 0.5f, float anim_t = 0.0f);
    void render_animated_splash_overlay(float t_sec, float progress, const std::string& status_msg, float reveal_alpha);
    void load_or_scan_library(bool force_rescan);
    void apply_scraped_metadata_to_library();
    void apply_single_scraped_meta(const ScrapedMetadata& m);
    void start_scrape_single(const GameItem& item);
    void start_scrape_all_missing(bool overwrite_all);
    void start_launchbox_db_sync();
    void ensure_picnic_shots_loaded();
    void preload_initial_art();

    bool reserve_art(size_t bytes);
    TextureId load_texture_offscreen(const std::string& path);
    void process_pending_textures(int max_per_frame);
    TextureId get_texture(const std::string& path, float* out_fade_alpha = nullptr);
    TextureId get_icon(const std::string& name);
    TextureId get_ui_texture(const std::string& name);
    TextureId system_art(const GameItem& item);
    TextureId get_folder_texture(const GameItem& item);

    void update_animations(float dt_sec);
    float smooth_menu_highlight(float target_y);

    ThemePalette active_palette() const;
    void refresh_selected_trophies();
    void merge_custom_folders_into_library();

    Categories categories_;
    struct GenreSetup {
        bool open=false;
        int step=-1, cursor=0;
        std::set<int> selected;
        Categories::Groups groups;
        std::vector<int> games;
        std::vector<int> order;
    } setup_;
    void begin_genres();
    void genre_input(const InputState&);
    void genre_screen(const ThemePalette&);
    bool category_open_=false;
    Spring1D welcome_row_{},card_slide_{},setup_focus_{};
    float fps_elapsed_=0;
    int fps_frames_=0,fps_=0;
    std::vector<int> sort_cards_;
    size_t sort_index_=0;
    float swipe_x_=0;
    int widget_focus_=-1, last_power_=-1,last_wifi_=-1,last_charge_=-1;
    float telemetry_check_=0,weather_next_=0;
    std::string weather_city_,weather_value_="Set city",weather_result_;
    std::thread weather_worker_;
    std::atomic<bool> weather_ready_{false};
    void fetch_weather();
    TextureId border_art(const GameItem&);
    int welcome_=-1, qr_side_=0;
    bool welcome_category_=true, welcome_normal_=false, welcome_builtin_=true;
    bool key_ready_=false, welcome_genres_=false;
    TextureId qr_=kInvalidTexture;
    std::string pair_message_;
    void welcome_start();
    void welcome_input(const InputState&);
    void welcome_render(const ThemePalette&);
    void stop_phone();
    void start_phone();
    int category_cursor_=0;
    void category_input(const InputState&);
    void category_screen(const ThemePalette&);
    void rebuild_active_list();
    void restore_selection_from_state();
    void sync_state_from_selection();
    void persist_state();

    void handle_input(const InputState& in, float dt_sec);
    void open_shortcut(Shortcut action);
    void open_shelf(Shelf shelf);
    void open_game_details(int index, AppOverlay parent, int tab);
    void update_widget_stats();
    void handle_widget_input(const InputState& in);
    void activate_widget(Widget kind);
    void draw_iisu_panel(Rect rect, const ThemePalette& pal, float radius = 24);
    void draw_iisu_backdrop(const ThemePalette& pal, const char* key, float alpha);
    void draw_focus(Rect target, const ThemePalette& pal, float radius);
    TextureId cover_or_icon(const GameItem& game);
    void render_widgets(const ThemePalette& pal);
    void render_widget(const ThemePalette& pal, Widget kind, Rect r, bool compact);
    std::string fit_label(const std::string& text, float width, float size);
    void handle_home_input(const InputState& in);
    void handle_game_info_input(const InputState& in);
    void handle_start_menu_input(const InputState& in);
    void handle_item_menu_input(const InputState& in);
    void handle_settings_input(const InputState& in);
    void handle_app_drawer_input(const InputState& in);
    void handle_blur_poc_input(const InputState& in);
    void handle_mock_running_input(const InputState& in);
    void handle_presets_input(const InputState& in);
    void handle_log_pod_input(const InputState& in);
    void handle_picnic_pod_input(const InputState& in);
    void handle_quick_settings_input(const InputState& in);
    void handle_search_input(const InputState& in);
    void handle_player_picker_input(const InputState& in);
    void handle_scan_settings_input(const InputState& in);
    void handle_diagnostics_input(const InputState& in);
    void handle_silk_pod_input(const InputState& in);
    void handle_scrape_input(const InputState& in);

    void activate_selected_item(bool bypass_info);
    void launch_item(const GameItem& item);
    void enter_folder(const std::string& folder_id);
    void exit_folder();
    void cycle_zoom(int delta);
    void export_rtl_theme_if_active();
    void create_custom_folder();
    void add_selected_to_custom_folder();
    void run_hardware_self_check();

    void draw_soft_shadow(Rect r, float radius, const ThemePalette& pal);
    void draw_cocoon_cursor(Rect r, float radius, Color col, CursorStyle style);
    void draw_cocoon_row_selection(Rect row, Color accent, const ThemePalette& pal, float radius = 14.0f);
    void draw_cocoon_screen_header(const ThemePalette& pal, const std::string& title,
                                   const std::string& back_icon = "back",
                                   const std::string& right_label = "",
                                   const std::string& right_icon = "",
                                   Color right_bg = Color{0, 0, 0, 0});
    void draw_cocoon_slider(Rect track, float frac, Color accent, const ThemePalette& pal);
    void draw_cocoon_tile(Rect tile, const GameItem& item, const ThemePalette& pal, bool is_sel, bool is_picked);
    void draw_wrapped_text(float x, float y, float max_w, const std::string& text,
                           float font_px, Color color, int max_lines = 4);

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
    void render_presets_overlay(const ThemePalette& pal);
    void render_log_pod(const ThemePalette& pal);
    void render_picnic_pod(const ThemePalette& pal);
    void render_quick_settings(const ThemePalette& pal);
    void render_search_overlay(const ThemePalette& pal);
    void render_player_picker(const ThemePalette& pal);
    void render_scan_settings(const ThemePalette& pal);
    void render_diagnostics(const ThemePalette& pal);
    void render_silk_pod(const ThemePalette& pal);
    void render_scrape_overlay(const ThemePalette& pal);
    void render_toast(const ThemePalette& pal);

    IPlatform& platform_;
    WindowLayer renderer_;
    StartupOptions startup_opts_{};
    AsyncImageLoader img_loader_{};
    ScrapeWorker scrape_worker_{};
    SilkPodWorker silk_worker_{};

    LauncherSettings settings_{};
    SavedSessionState session_{};
    ReturnPluginStatus return_plugin_status_ = ReturnPluginStatus::None;
    LibraryData library_{};
    std::vector<GameItem> active_items_;
    std::unordered_map<std::string, ScrapedMetadata> scraped_meta_;

    // Modular themes, Home presets, per-game player overrides, custom folders, ROM scan dirs & sorting
    std::vector<CustomThemeDef> custom_themes_;
    int active_custom_theme_idx_ = -1;
    std::vector<HomePreset> presets_;
    void apply_players();
    PlayerOverrideMap player_overrides_;
    std::vector<FolderItem> custom_folders_;
    RomScanConfig rom_scan_cfg_{};
    UserLibraryMeta user_meta_{};
    LibrarySortMode sort_mode_ = LibrarySortMode::Manual;
    std::string installed_runners_;
    std::vector<RunnerStatus> runner_statuses_;
    std::string diag_self_check_msg_;

    // Cached trophies for Game Info -> Achievements tab
    std::string cached_trophy_game_id_;
    TrophySetSummary cached_trophies_{};

    // Lazily scanned screenshot paths for Picnic Pod
    std::vector<std::pair<std::string, std::string>> picnic_shots_;
    bool picnic_shots_loaded_ = false;

    AppOverlay overlay_ = AppOverlay::None;
    AppOverlay prev_overlay_ = AppOverlay::None;
    bool focus_on_dock_ = false;
    int dock_index_ = 0;

    bool edit_grid_mode_ = false;
    int edit_picked_index_ = -1;
    std::vector<GameItem> edit_undo_snapshot_;

    int game_info_tab_ = 0;
    int media_cursor_=0, rating_=0;
    std::vector<std::pair<std::string,std::string>> media_;
    std::string review_, review_path_, details_id_;
    void load_details(const GameItem&);
    TextureId motion_cover(const GameItem&,TextureId);
    bool game_info_tabs_open_ = false;
    int menu_cursor_ = 0;
    int settings_cursor_ = 0;
    Shelf shelf_ = Shelf::Apps;
    std::vector<int> drawer_indices_;
    std::vector<TileHitBox> drawer_hits_;
    float drawer_scroll_ = 0;
    int drawer_cursor_ = 0;
    int detail_index_ = -1;
    AppOverlay detail_parent_ = AppOverlay::None;
    int log_cursor_ = 0;
    std::vector<int> most_played_;
    int moving_widget_=-1;
    int widget_cursor_ = 0, return_index_ = -1;
    enum class WidgetView { List, Images, Position, Expanded, Notices };
    WidgetView widget_view_ = WidgetView::List;
    std::vector<std::string> image_choices_;
    struct Notice { std::string text, id, icon; };
    std::vector<Notice> notices_;
    Rect alerts_hit_{};
    int image_cursor_=0, draft_anchor_=4, draft_size_=0;
    bool draft_fill_=true, unread_=false, editing_gallery_=false;
    void edit_image();
    void draw_photo(Rect,TextureId,int,bool);
    void widget_modal(const ThemePalette&);
    void notify_event(const std::string&, const std::string& id = {});
    void app_toast(const std::string& id, const std::string& message);
    void notice_icon(const Notice&, Rect);
    int recent_index_ = -1;
    int favorites_ = 0;
    int played_ = 0;
    int64_t play_seconds_ = 0;
    std::vector<TileHitBox> pinned_hits_;
    Rect last_dock_rect_{};
    bool photo_fullscreen_ = false;
    int preset_cursor_ = 0;
    int quick_cursor_ = 0;
    int picnic_cursor_ = 0;
    int player_cursor_ = 0;
    int scan_cursor_ = 0;
    int silk_tab_ = 0;     // 0=Themes, 1=Assets
    int silk_cursor_ = 0;
    bool scrape_cue_pending_ = false;
    bool launchbox_db_ready_ = false;
    bool sleep_armed_ = false;
    bool reboot_armed_ = false;

    // Search overlay state
    const std::vector<const GameItem*>& search_results();
    std::vector<const GameItem*> search_results_;
    int cached_search_platform_ = -2;
    std::string cached_query_;
    Rect search_bar_{};
    std::array<Rect,9> search_chips_{};
    std::vector<TileHitBox> search_hits_;
    std::string search_query_;
    int search_platform_filter_ = -1;  // -1 = All
    int search_cursor_ = 0;

    // Touch hit-boxes and swipe gesture state
    std::vector<TileHitBox> last_tile_rects_;
    Rect last_right_pill_rect_{};
    Vec2 touch_start_pos_{};
    Spring1D strip_scroll_{}, strip_focus_x_{}, strip_focus_y_{}, drawer_motion_{}, search_motion_{};
    bool strip_focus_ready_=false;
    std::unordered_set<std::string> requested_art_;
    bool strip_ready_ = false, dragging_ = false;
    float hold_time_ = 0, scroll_origin_ = 0;
    Vec2 drag_pos_{};
    void save_tile_order();
    void render_medium(const ThemePalette&);
    void fitted_art(Rect, TextureId, float radius = 0, float alpha = 1);
    void showcase(const GameItem&, Rect, const ThemePalette&);
    bool touch_tracking_ = false;

    // 60 FPS Spring & Transition Animation State
    float anim_time_ = 0.0f;
    float frame_dt_ = 1.0f / 60.0f;
    Spring1D cursor_x_{};
    Spring1D cursor_y_{};
    Spring1D cursor_w_{};
    Spring1D cursor_h_{};
    bool cursor_initialized_ = false;
    float scroll_offset_ = 0.0f;

    // Per-tile spring scale + bounce impulse & grid page/folder transitions
    int prev_selected_index_ = -1;
    int prev_grid_page_ = 0;
    Spring1D page_slide_x_{};
    Spring1D folder_zoom_{};
    float folder_alpha_ = 1.0f;
    std::array<Spring1D, 72> tile_scales_{};

    // Hero top-banner crossfade + title slide
    std::string cur_hero_item_id_;
    std::string prev_hero_path_;
    bool prev_hero_is_folder_ = false;
    Color prev_hero_color_ = Color::from_hex(0x4F8EF7);
    std::string prev_hero_icon_ = "folder";
    float hero_fade_ = 1.0f;
    float hero_title_slide_ = 0.0f;

    // Dock glide & icon spring bounce
    Spring1D dock_hl_x_{};
    bool dock_hl_init_ = false;
    std::array<Spring1D, 6> dock_scales_{};

    // Overlay entrance + menu row highlight glide + tab/carousel springs
    float overlay_anim_ = 1.0f;
    AppOverlay closing_ = AppOverlay::None;
    float search_scroll_ = 0;
    Spring1D focus_x_, focus_y_;
    bool focus_init_ = false;
    bool replacing_window_ = false;
    float toast_age_ = 0;
    std::string last_toast_;
    Spring1D menu_hl_y_{};
    bool menu_hl_init_ = false;
    Spring1D picnic_slide_{};
    bool picnic_slide_init_ = false;
    Spring1D silk_tab_slide_{};
    Spring1D info_tab_slide_{};
    float hero_scale_ = 1.0f;
    float press_bounce_ = 0.0f;

    // Animated Cocoon boot loading screen & home staggered reveal
    bool first_scan_=false;
    bool boot_splash_active_ = false;
    float boot_splash_timer_ = 0.0f;
    std::string boot_splash_status_ = "Waking up Cocoon...";
    float home_enter_anim_ = 1.0f;

    // Low-res cached blur state
    bool blur_dirty_ = true;
    std::string last_blur_hero_path_;
    ThemeMode last_blur_theme_ = ThemeMode::Dark;
    int last_blur_accent_ = -1;
    int last_blur_custom_theme_ = -1;
    int blur_recompute_count_ = 0;

    // Mock launch/return state
    GameItem mock_running_item_{};
    std::string mock_launch_uri_;
    float mock_elapsed_sec_ = 0.0f;

    // Status toast
    std::string toast_msg_;
    float toast_timer_ = 0.0f;

    int backdrop_state_=-1;
    int frame_count_ = 0;
    bool screenshot_taken_ = false;
    bool in_frame_ = false;

    struct ArtCacheEntry {
        TextureId tex = kInvalidTexture;
        int last_used_frame = 0;
        float loaded_time = -10.0f;
        size_t bytes = 0;
    };
    std::unordered_map<std::string, TextureId> ui_cache_;
    std::unordered_map<std::string, TextureId> icon_cache_;
    std::unordered_map<std::string, ArtCacheEntry> art_cache_;
    std::unordered_set<std::string> failed_tex_paths_;
    std::vector<std::string> pending_tex_loads_;
    std::unordered_set<std::string> pending_tex_set_;
};

}  // namespace cocoon
