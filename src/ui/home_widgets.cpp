#include "ui/launcher_app.hpp"

#include <algorithm>
#include <numeric>
#include "data/state_store.hpp"

namespace cocoon {

void LauncherApp::draw_iisu_panel(Rect r, const ThemePalette& pal, float radius) {
    // Layer the translucent Android card over the native material, with a solid
    // fallback if the texture or custom blur shader is unavailable.
    renderer_.draw_glass_panel(r, pal.card_bg, pal.glass_rim, radius, settings_.surface_material);
    auto card = get_ui_texture(pal.is_light ? "iisu_card_light" : "iisu_card_dark");
    if (card) renderer_.draw_textured_rect(r, card, {1,1,1,pal.is_light ? .62f : .52f}, radius);
}

void LauncherApp::draw_iisu_backdrop(const ThemePalette& pal, const char* key, float alpha) {
    std::string name = std::string("iisu_") + key + (pal.is_light ? "_light" : "_dark");
    TextureId image = get_ui_texture(name);
    if (!image) image = get_texture(platform_.asset_root() + "/ui/" + name + ".png");
    if (image) renderer_.draw_textured_rect({0,0,960,544}, image, {1,1,1,alpha});
}

TextureId LauncherApp::cover_or_icon(const GameItem& game) {
    TextureId art = get_texture(game.cover_path);
    if (art) return art;
    if (game.is_folder) return get_ui_texture("iisu_no_folder_icon");
    return get_ui_texture(game.platform == PlatformKind::Homebrew ? "iisu_no_console_icon" : "iisu_no_rom_icon");
}

void LauncherApp::draw_focus(Rect target, const ThemePalette& pal, float radius) {
    if (!focus_init_ || !startup_opts_.screenshot_path.empty() ||
        std::abs(target.y - focus_y_.value) > 280 || std::abs(target.x - focus_x_.value) > 600) {
        focus_x_.reset(target.x);
        focus_y_.reset(target.y);
        focus_init_ = true;
    } else {
        focus_x_.step(target.x, 830, 54, frame_dt_);
        focus_y_.step(target.y, 830, 54, frame_dt_);
    }
    const float alpha = .89f + .11f * std::sin(anim_time_ * 3.8f);
    renderer_.draw_rect_outline({focus_x_.value-3, focus_y_.value-3, target.w+6, target.h+6},
                                pal.accent_start.with_alpha(alpha), 3.f, radius);
}

std::string LauncherApp::fit_label(const std::string& text, float width, float size) {
    if (renderer_.measure_text(text, size, true) <= width) return text;
    const float limit = width - renderer_.measure_text("...", size, true);
    size_t lo = 0, hi = text.size();
    while (lo + 1 < hi) {
        size_t mid = (lo + hi) / 2;
        if (renderer_.measure_text(std::string_view(text).substr(0, mid), size, true) <= limit)
            lo = mid;
        else hi = mid;
    }
    while (lo && (static_cast<unsigned char>(text[lo]) & 0xC0) == 0x80) --lo;
    return text.substr(0, lo) + "...";
}

void LauncherApp::open_shortcut(Shortcut action) {
    switch (action) {
        case Shortcut::Widgets:
            platform_.play_sfx("iisu_open");
            ensure_picnic_shots_loaded();
            overlay_ = AppOverlay::Widgets;
            break;
        case Shortcut::Apps: open_shelf(Shelf::Apps); break;
        case Shortcut::Games: open_shelf(Shelf::Games); break;
        case Shortcut::Trophies: open_shelf(Shelf::Trophies); break;
        case Shortcut::Friends:
            platform_.play_sfx("iisu_friends");
            persist_state();
            if (settings_.mock_mode || library_.using_mock_data || !platform_.open_friends()) {
                toast_msg_ = (settings_.mock_mode || library_.using_mock_data) ? "Friends opens on PS Vita outside Mock Mode"
                                                 : "Could not open the PS Vita Friends app";
                toast_timer_ = 2.8f;
            }
            break;
        case Shortcut::Search:
            platform_.play_sfx(settings_.iisu_dock ? "iisu_open_apps" : "silk_search");
            search_cursor_ = 0;
            overlay_ = AppOverlay::Search;
            break;
        case Shortcut::Silk:
            platform_.play_sfx("silk_select");
            silk_cursor_ = 0;
            overlay_ = AppOverlay::SilkPod;
            if (!silk_worker_.snapshot().catalog_ready)
                silk_worker_.fetch_catalog_async(platform_.data_root(), false);
            break;
        case Shortcut::Log:
            log_cursor_ = 0;
            platform_.play_sfx("log_select");
            overlay_ = AppOverlay::LogPod;
            break;
        case Shortcut::Picnic:
            platform_.play_sfx("picnic_select");
            ensure_picnic_shots_loaded();
            picnic_cursor_ = 0;
            photo_fullscreen_ = false;
            overlay_ = AppOverlay::PicnicPod;
            break;
        case Shortcut::Settings:
            platform_.play_sfx("select");
            settings_cursor_ = 0;
            overlay_ = AppOverlay::Settings;
            break;
    }
}

void LauncherApp::open_shelf(Shelf shelf) {
    shelf_ = shelf;
    drawer_indices_.clear();
    drawer_hits_.clear();
    for (size_t i = 0; i < library_.games.size(); ++i)
        if (on_shelf(library_.games[i], shelf)) drawer_indices_.push_back(static_cast<int>(i));
    drawer_cursor_ = 0;
    drawer_scroll_ = 0;
    overlay_ = AppOverlay::AppDrawer;
    platform_.play_sfx("iisu_open_apps");
}

void LauncherApp::open_game_details(int index, AppOverlay parent, int tab) {
    detail_index_ = index;
    detail_parent_ = parent;
    game_info_tab_ = tab;
    game_info_tabs_open_ = true;
    overlay_ = AppOverlay::GameInfo;
    refresh_selected_trophies();
    platform_.play_sfx("hero_info_on");
}

// The launcher owns the game vector. Store indices only until the next library rebuild.
void LauncherApp::update_widget_stats() {
    favorites_ = played_ = 0;
    play_seconds_ = 0;
    recent_index_ = -1;
    int64_t newest = 0;
    const auto& games = library_.games;
    for (size_t i = 0; i < games.size(); ++i) {
        const auto& game = games[i];
        favorites_ += game.favorite;
        played_ += game.playtime_seconds > 0;
        play_seconds_ += std::max(0, game.playtime_seconds);
        auto it = user_meta_.last_played_epoch.find(game.id);
        int64_t time = it == user_meta_.last_played_epoch.end() ? 0 : it->second;
        if (game.id == session_.last_launched_id) time = std::max(time, session_.last_launch_epoch);
        if (time > newest || (game.id == session_.last_launched_id && time == newest)) {
            newest = time;
            recent_index_ = static_cast<int>(i);
        }
    }
    most_played_.resize(games.size());
    std::iota(most_played_.begin(), most_played_.end(), 0);
    const auto n = std::min<size_t>(5, games.size());
    std::partial_sort(most_played_.begin(), most_played_.begin() + n, most_played_.end(),
                      [&](int a, int b) {
        int left = games[a].playtime_seconds, right = games[b].playtime_seconds;
        return left == right ? a < b : left > right;
    });
    most_played_.resize(n);
    log_cursor_ = 0;
}

void LauncherApp::activate_widget(Widget kind) {
    switch (kind) {
        case Widget::Continue:
            if (recent_index_ < 0) open_shelf(Shelf::Games);
            else if (settings_.show_info_before_launch)
                open_game_details(recent_index_, overlay_, 0);
            else launch_item(library_.games[recent_index_]);
            break;
        case Widget::Favorites: open_shelf(Shelf::Favorites); break;
        case Widget::Playtime: open_shortcut(Shortcut::Log); break;
        case Widget::Library: open_shortcut(Shortcut::Apps); break;
        case Widget::System:
            platform_.play_sfx("status_open");
            quick_cursor_ = 0;
            overlay_ = AppOverlay::QuickSettings;
            break;
        case Widget::Gallery: open_shortcut(Shortcut::Picnic); break;
        case Widget::Count: break;
    }
}

void LauncherApp::handle_widget_input(const InputState& in) {
    auto key = [&](Action a) { return has_action(in.pressed, a); };
    if (key(Action::Cancel) || (in.touch_released && in.touch_pos.y < 115)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("iisu_close");
        return;
    }
    if (in.touch_released) {
        for (int i = 0; i < kWidgetCount; ++i) {
            if (widget_rect(i).contains(in.touch_pos.x, in.touch_pos.y)) {
                widget_cursor_ = i;
                activate_widget(settings_.widgets[i]);
                return;
            }
        }
    }
    if (key(Action::Left) || key(Action::Right) || key(Action::Up) || key(Action::Down)) {
        int delta = key(Action::Left) ? -1 : key(Action::Right) ? 1 : 3;
        widget_cursor_ = (widget_cursor_ + delta + kWidgetCount) % kWidgetCount;
        platform_.play_sfx("iisu_menu_nav");
    } else if (key(Action::Confirm)) {
        activate_widget(settings_.widgets[widget_cursor_]);
    } else if (key(Action::Menu) || key(Action::L1) || key(Action::R1)) {
        if (key(Action::Menu)) {
            auto kind = settings_.widgets[widget_cursor_];
            settings_.hidden_widgets ^= 1u << static_cast<unsigned>(kind);
            platform_.play_sfx(widget_hidden(settings_, kind) ? "toggle_off" : "toggle");
        } else {
            int target = (widget_cursor_ + (key(Action::L1) ? -1 : 1) + kWidgetCount) % kWidgetCount;
            std::swap(settings_.widgets[widget_cursor_], settings_.widgets[target]);
            widget_cursor_ = target;
            platform_.play_sfx("place");
        }
        sync_state_from_selection();
        if (!save_settings_and_state(platform_.data_root(), settings_, session_)) {
            toast_msg_ = "Could not save your widget layout";
            toast_timer_ = 2.5f;
        }
    }
}

void LauncherApp::render_widget(const ThemePalette& pal, Widget kind, Rect r, bool compact) {
    std::string label, value, detail;
    const char* icon = "home";
    uint32_t color = 0;
    TextureId cover = kInvalidTexture;
    switch (kind) {
        case Widget::Continue:
            label = "Continue"; icon = "play"; color = 0x7950EC;
            if (recent_index_ >= 0) {
                const auto& game = library_.games[recent_index_];
                value = game.title;
                detail = platform_short_name(game.platform);
                cover = get_texture(game.cover_path);
            } else {
                cover = get_ui_texture("iisu_flat_rom");
                value = "Pick a game";
                detail = "Your last game will appear here";
            }
            break;
        case Widget::Favorites:
            label = "Favorites"; icon = "heart"; color = 0xE83E72;
            value = std::to_string(favorites_) + (favorites_ == 1 ? " title" : " titles");
            detail = favorites_ ? "Open your collection" : "Use Triangle on a game to add it";
            break;
        case Widget::Playtime:
            label = "Playtime"; icon = "stopwatch"; color = 0x2F78D9;
            value = std::to_string(play_seconds_ / 3600) + "h " + std::to_string(play_seconds_ / 60 % 60) + "m";
            cover = get_ui_texture("iisu_flat_retro");
            detail = std::to_string(played_) + " played   /   Open Log Pod";
            break;
        case Widget::Library:
            label = "Library"; icon = "apps"; color = 0xE84A45;
            value = std::to_string(library_.games.size()) + " titles";
            cover = get_ui_texture("iisu_flat_apps");
            detail = "All apps and games";
            break;
        case Widget::System: {
            auto tel = platform_.telemetry();
            label = "System"; icon = tel.battery_charging ? "battery_charging" : "battery"; color = 0x058F79;
            value = tel.clock_text + "   " + std::to_string(tel.battery_percent) + "%";
            detail = std::string(tel.wifi_connected ? "Wi-Fi" : "Offline") + "   /   Quick settings";
            break;
        }
        case Widget::Gallery:
            label = "Gallery"; icon = "picnic"; color = 0xC46129;
            value = "Picnic Pod";
            detail = "Browse screenshots and artwork";
            if (!picnic_shots_.empty()) cover = get_texture(picnic_shots_.front().second);
            break;
        case Widget::Count: return;
    }
    const Color accent = Color::from_hex(color);
    const float pad = compact ? 12 : 18;
    const float sz = compact ? 32 : 46;
    draw_soft_shadow(r, 18, pal);
    if (compact) renderer_.draw_rect(r, pal.card_bg.with_alpha(.97f), 18);
    else draw_iisu_panel(r, pal, 18);
    Rect art{r.x+pad, r.y+pad, sz, sz};
    if (cover) renderer_.draw_textured_rect(art, cover, {1,1,1,1}, 10);
    else {
        renderer_.draw_rect(art, accent, 11);
        renderer_.draw_textured_rect({art.x+sz*.21f, art.y+sz*.21f, sz*.58f, sz*.58f}, kind == Widget::Gallery ? get_ui_texture("iisu_camera") : get_icon(icon), {1,1,1,1});
    }
    renderer_.draw_text(art.x+sz+10, art.y+sz*.5f-9, label, compact ? 14 : 16,
                        pal.text_primary, TextAlign::Left, true);
    float size = compact ? 17 : 23;
    renderer_.draw_text(r.x+pad, r.y+(compact ? 59 : 78), fit_label(value, r.w-2*pad, size), size,
                        pal.text_primary, TextAlign::Left, true);
    if (!compact)
        renderer_.draw_text(r.x+pad, r.y+118, fit_label(detail, r.w-2*pad, 13), 13,
                            pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_widgets(const ThemePalette& pal) {
    const bool light = pal.is_light;
    const Rect screen{0,0,960,544};
    renderer_.draw_rect(screen, pal.bg_top);
    renderer_.draw_textured_rect(screen, get_ui_texture(light ? "iisu_dots_light" : "iisu_dots_dark"));
    TextureId header = get_ui_texture(light ? "iisu_home_hero_light" : "iisu_home_hero_dark");
    if (header) renderer_.draw_textured_rect({0,-86,960,204}, header);
    renderer_.draw_gradient_rect({0,60,960,60}, {0,0,0,0}, pal.bg_top);
    renderer_.draw_rect({30,30,270,58}, {0,0,0,.68f}, 29);
    renderer_.draw_textured_rect({38,35,48,48}, get_ui_texture("iisu_flat_home"));
    renderer_.draw_text(98,43,"Home widgets",24,{1,1,1,1},TextAlign::Left,true);
    renderer_.draw_rect({549,40,380,38}, {0,0,0,.68f}, 19);
    renderer_.draw_text(739,50,"First two enabled widgets appear on the banner",14,{1,1,1,1},TextAlign::Center,true);
    int enabled = 0;
    const float arrival = window_ease(overlay_anim_);
    Rect focus{};
    for (int i=0; i<kWidgetCount; ++i) {
        auto kind = settings_.widgets[i];
        Rect r = widget_rect(i);
        r.y += (1.f - arrival) * (18.f + 8.f * (i / 3));
        render_widget(pal, kind, r, false);
        if (i == widget_cursor_) focus = r;
        bool hidden = widget_hidden(settings_, kind);
        const char* tag = hidden ? "Off" : (++enabled <= 2 ? "Home" : "Ready");
        Color bg = (hidden || enabled > 2) ? pal.badge_bg : Color::from_hex(0x086554);
        renderer_.draw_rect({r.x+r.w-78,r.y+21,62,28}, bg, 14);
        renderer_.draw_text(r.x+r.w-47,r.y+27,tag,13,
                            hidden || enabled > 2 ? pal.text_primary : Color{1,1,1,1},TextAlign::Center,true);
    }
    draw_focus(focus, pal, 21);
    renderer_.draw_rect({34,487,892,39},pal.pill_bg,20);
    const bool circle = platform_.telemetry().enter_is_circle;
    std::string help = circle ? "O Open     X Back" : "X Open     O Back";
    help += "       L / R Move       Triangle Show or hide on banner";
    renderer_.draw_text(480,497,help,15,pal.text_primary,TextAlign::Center,true);
}

}  // namespace cocoon
