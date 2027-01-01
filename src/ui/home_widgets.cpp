#include "ui/launcher_app.hpp"

#include <algorithm>
#include <numeric>
#include "net/http_client.hpp"
#include <fstream>
#include <filesystem>
#include <ctime>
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
    if (auto system=system_art(game)) return system;
    TextureId art = motion_cover(game,get_texture(game.cover_path));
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
            widget_view_=WidgetView::List;
            platform_.play_sfx("iisu_open");
            ensure_picnic_shots_loaded();
            overlay_ = AppOverlay::Widgets;
            break;
        case Shortcut::Apps: open_shelf(Shelf::Apps); break;
        case Shortcut::Games: open_shelf(Shelf::Games); break;
        case Shortcut::Trophies: open_shelf(Shelf::Trophies); break;
        case Shortcut::Notifications:
            platform_.play_sfx("iisu_open");
            widget_view_=WidgetView::Notices;
            unread_=false;
            overlay_=AppOverlay::Widgets;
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
        if (shelf==Shelf::Apps ? (library_.games[i].platform==PlatformKind::Homebrew && !categories_.games.count(library_.games[i].id)) :
            shelf==Shelf::Games ? (library_.games[i].platform!=PlatformKind::Homebrew || categories_.games.count(library_.games[i].id)) : on_shelf(library_.games[i], shelf)) drawer_indices_.push_back(static_cast<int>(i));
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
    return_index_=-1;
    int64_t oldest=0;
    for (size_t i=0;i<games.size();++i) {
        auto stamp=user_meta_.last_played_epoch.find(games[i].id);
        if (int(i)==recent_index_ || stamp==user_meta_.last_played_epoch.end() || stamp->second<=0) continue;
        if (!oldest || stamp->second<oldest) { oldest=stamp->second; return_index_=int(i); }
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

void LauncherApp::fetch_weather(){
    if(weather_worker_.joinable()||weather_city_.empty())return;
    std::string city;
    for(unsigned char c:weather_city_){
        if(std::isalnum(c)||c=='-')city+=c;
        else {char code[4];std::snprintf(code,sizeof(code),"%%%02X",c);city+=code;}
    }
    weather_next_=anim_time_+1800;
    weather_value_="Updating";
    weather_worker_=std::thread([this,city]{
        auto res=http_get("https://wttr.in/"+city+"?format=%25t&m",{},6000,256);
        weather_result_=res.ok() && res.body.size()<24 && res.body.find('C')!=std::string::npos ? res.body:"Offline";
        weather_ready_=true;
    });
}

void LauncherApp::activate_widget(Widget kind) {
    switch (kind) {
        case Widget::Continue:
            if (recent_index_ < 0) open_shelf(Shelf::Games);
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
        case Widget::Image:
            if (settings_.widget_image.empty()) edit_image();
            else { widget_view_=WidgetView::Expanded; overlay_=AppOverlay::Widgets; }
            break;
        case Widget::Return:
            if (return_index_>=0) launch_item(library_.games[return_index_]);
            else open_shelf(Shelf::Games);
            break;
        case Widget::Achievements: open_shelf(Shelf::Trophies); break;
        case Widget::Music:
            platform_.toggle_music();
            if(platform_.music_state()==1){toast_msg_="Music: ux0:data/Home/music.wav  (48 kHz stereo PCM16)";toast_timer_=3;}
            break;
        case Widget::Battery: overlay_=AppOverlay::QuickSettings;quick_cursor_=0;break;
        case Widget::Alerts:open_shortcut(Shortcut::Notifications);break;
        case Widget::Weather:{
            std::string value;
            if(!weather_worker_.joinable() && platform_.prompt_text_input("Weather city (wttr.in)",weather_city_,value)){
                weather_city_=value.substr(0,64);
                std::ofstream(platform_.data_root()+"/weather.city")<<weather_city_;
                weather_value_="Set city";fetch_weather();
            }
            break;
        }
        case Widget::Shuffle: {
            if(library_.games.empty())break;
            size_t i=static_cast<size_t>(anim_time_*1000)%library_.games.size();
            for(size_t j=0;j<library_.games.size();j++,i=(i+1)%library_.games.size()){
                if(!library_.games[i].is_folder){launch_item(library_.games[i]);break;}
            }
            break;
        }
        case Widget::Tasks: open_shortcut(Shortcut::Notifications); break;
        case Widget::Clock: case Widget::Calendar:
            overlay_=AppOverlay::QuickSettings; quick_cursor_=0; break;
        case Widget::Gallery:
            if (settings_.gallery_image.empty()) open_shortcut(Shortcut::Picnic);
            else { widget_view_=WidgetView::Expanded; overlay_=AppOverlay::Widgets; }
            break;
        case Widget::Count: break;
    }
}

void LauncherApp::app_toast(const std::string& id, const std::string& message) {
    toast_msg_=last_toast_=message;
    toast_age_=0;
    notify_event(message,id);
}

void LauncherApp::notice_icon(const Notice& note, Rect box) {
    auto art=get_texture(note.icon);
    if (!art) art=get_ui_texture(note.id.empty()?"iisu_bell_icon":"iisu_apps_sel");
    fitted_art(box,art,box.w*.5f);
}

void LauncherApp::notify_event(const std::string& msg, const std::string& id) {
    auto* app=id.empty()?nullptr:library_.find_game_mut(id);
    notices_.insert(notices_.begin(),Notice{platform_.telemetry().clock_text+"    "+msg,id,app?app->cover_path:""});
    if (notices_.size()>7) notices_.pop_back();
    unread_=widget_view_!=WidgetView::Notices || overlay_!=AppOverlay::Widgets;
}

void LauncherApp::edit_image() {
    namespace fs=std::filesystem;
    image_choices_.clear();
    std::error_code ec;
    fs::path dir=fs::path(platform_.data_root())/"widgets";
    fs::create_directories(dir,ec);
    fs::directory_iterator it(dir,ec),end;
    while (!ec && it!=end && image_choices_.size()<256) {
        auto ext=it->path().extension().string();
        if (it->is_regular_file(ec) && (ext==".png"||ext==".jpg"||ext==".jpeg"||
                ext==".PNG"||ext==".JPG"||ext==".JPEG")) image_choices_.push_back(it->path().string());
        it.increment(ec);
    }
    std::sort(image_choices_.begin(),image_choices_.end());
    ensure_picnic_shots_loaded();
    for (auto& shot:picnic_shots_) image_choices_.push_back(shot.second);
    editing_gallery_=settings_.widgets[widget_cursor_]==Widget::Gallery;
    auto& current=editing_gallery_?settings_.gallery_image:settings_.widget_image;
    if (!current.empty()) image_choices_.insert(image_choices_.begin(),current);
    image_cursor_=0;
    draft_anchor_=editing_gallery_?settings_.gallery_anchor:settings_.image_anchor;
    draft_size_=editing_gallery_?settings_.gallery_size:settings_.image_size;
    draft_fill_=editing_gallery_?settings_.gallery_fill:settings_.image_fill;
    widget_view_=WidgetView::Images;
    overlay_=AppOverlay::Widgets;
}

void LauncherApp::draw_photo(Rect box,TextureId tex,int anchor,bool fill) {
    renderer_.draw_rect(box,Color::from_hex(0x192139),14);
    if (!tex) { fitted_art({box.x+box.w/2-22,box.y+box.h/2-22,44,44},get_ui_texture("iisu_camera")); return; }
    float ratio=renderer_.aspect(tex);
    if (!fill || ratio<.15f || ratio>7) { fitted_art(box,tex,12); return; }
    float width=std::max(box.w,box.h*ratio), height=width/ratio;
    float u=box.w/width, v=box.h/height;
    renderer_.draw_crop(box,tex,box.w==960?0:14,{(1-u)*(anchor%3)*.5f,(1-v)*(anchor/3)*.5f,u,v});
}

void LauncherApp::widget_modal(const ThemePalette& pal) {
    renderer_.draw_rect({0,0,960,544},pal.bg_top);
    draw_iisu_backdrop(pal,"detail",.62f);
    auto ink=pal.text_primary;
    if (widget_view_==WidgetView::Expanded) {
        draw_photo({12,12,936,520},get_texture(settings_.widgets[widget_cursor_]==Widget::Gallery?settings_.gallery_image:settings_.widget_image),4,false);
        renderer_.draw_rect({20,20,350,38},pal.pill_bg,19);
        draw_keys(40,29,"Square   Change image      Triangle   Remove",14,ink,TextAlign::Left,true);
        return;
    }
    bool notes=widget_view_==WidgetView::Notices;
    bool pick=widget_view_==WidgetView::Images;
    renderer_.draw_text(46,27,notes?"Notifications":pick?"Add Image Widget":"Position image",28,ink,TextAlign::Left,true);
    renderer_.draw_text(910,35,"Back",16,ink,TextAlign::Right,true);
    std::string help;
    if (notes) {
        if (notices_.empty()) renderer_.draw_text(480,240,"No new notifications",21,ink,TextAlign::Center,true);
        for (size_t i=0;i<notices_.size();i++) {
            float y=83+55*i;
            draw_iisu_panel({44,y,872,49},pal,17);
            notice_icon(notices_[i],{57,y+8,33,33});
            renderer_.draw_text(104,y+14,fit_label(notices_[i].text,780,16),16,ink,TextAlign::Left,true);
        }
        help="Triangle   Clear all";
    } else if (pick) {
        int first=image_cursor_/8*8;
        for (int i=first;i<std::min(first+8,int(image_choices_.size()));i++) {
            Rect r{44.f+221*(i%4),95.f+178*(i%8/4),207,161};
            draw_photo(r,get_texture(image_choices_[i]),4,false);
            if (i==image_cursor_) draw_focus(r,pal,14);
        }
        help="D-pad   Browse     Confirm   Choose     PNG or JPG in ux0:data/Home/widgets/";
    } else {
        Rect box=draft_size_==0?Rect{202,113,556,332}:draft_size_==1?Rect{314,113,332,332}:Rect{348,113,264,332};
        draw_photo(box,get_texture(image_choices_[image_cursor_]),draft_anchor_,draft_fill_);
        renderer_.draw_text(480,74,std::string(draft_size_==0?"Wide":draft_size_==1?"Square":"Tall")+
            (draft_fill_?"    Fill":"    Fit"),16,ink,TextAlign::Center,true);
        help="D-pad   Align      L / R   Size      Square   Fit or fill      Confirm   Pin to Home";
    }
    draw_keys(480,487,help,16,ink,TextAlign::Center,true);
}

void LauncherApp::handle_widget_input(const InputState& in) {
    auto key = [&](Action a) { return has_action(in.pressed, a); };
    bool back=key(Action::Cancel) || (in.touch_released && in.touch_pos.y<72);
    if (widget_view_!=WidgetView::List) {
        if (back) {
            if (widget_view_==WidgetView::Notices || widget_view_==WidgetView::Expanded) overlay_=AppOverlay::None;
            widget_view_=widget_view_==WidgetView::Position ? WidgetView::Images : WidgetView::List;
            platform_.play_sfx("iisu_close");
            return;
        }
        if (widget_view_==WidgetView::Notices) {
            if (key(Action::Menu) || (in.touch_released && in.touch_pos.y>460)) notices_.clear();
        } else if (widget_view_==WidgetView::Expanded) {
            if (key(Action::Menu)) {
                if (settings_.widgets[widget_cursor_]==Widget::Gallery) settings_.gallery_image.clear();
                else { settings_.widget_image.clear(); settings_.hidden_widgets |= 1u<<unsigned(Widget::Image); }
                widget_view_=WidgetView::List;
                persist_state();
            } else if (key(Action::Info)) edit_image();
            else if (key(Action::Confirm) || in.touch_released) { widget_view_=WidgetView::List; overlay_=AppOverlay::None; }
        } else if (widget_view_==WidgetView::Images) {
            int n=int(image_choices_.size());
            if (!n) return;
            int d=key(Action::Left)?-1:key(Action::Right)?1:key(Action::Up)?-4:key(Action::Down)?4:0;
            image_cursor_=(image_cursor_+d+4*n)%n;
            if (in.touch_released) {
                for (int i=image_cursor_/8*8;i<n && i<image_cursor_/8*8+8;++i) {
                    Rect r{44.f+221*(i%4),95.f+178*(i%8/4),207,161};
                    if (r.contains(in.touch_pos.x,in.touch_pos.y)) { image_cursor_=i; widget_view_=WidgetView::Position; break; }
                }
            }
            if (key(Action::Confirm)) widget_view_=WidgetView::Position;
        } else {
            int x=draft_anchor_%3,y=draft_anchor_/3;
            x=std::clamp(x+key(Action::Right)-key(Action::Left),0,2);
            y=std::clamp(y+key(Action::Down)-key(Action::Up),0,2);
            draft_anchor_=x+3*y;
            if (key(Action::Info)) draft_fill_=!draft_fill_;
            draft_size_=(draft_size_+3+key(Action::R1)-key(Action::L1))%3;
            if (key(Action::Confirm) || (in.touch_released && in.touch_pos.y>465)) {
                if (!get_texture(image_choices_[image_cursor_])) {
                    toast_msg_="Image unavailable or still loading"; toast_timer_=1.4f; return;
                }
                Widget kind=editing_gallery_?Widget::Gallery:Widget::Image;
                (editing_gallery_?settings_.gallery_image:settings_.widget_image)=image_choices_[image_cursor_];
                (editing_gallery_?settings_.gallery_size:settings_.image_size)=draft_size_;
                (editing_gallery_?settings_.gallery_anchor:settings_.image_anchor)=draft_anchor_;
                (editing_gallery_?settings_.gallery_fill:settings_.image_fill)=draft_fill_;
                auto& order=settings_.widgets;
                auto pos=std::find(order.begin(),order.end(),kind);
                if (pos!=order.end()) std::rotate(order.begin(),pos,pos+1);
                if(!settings_.pinned_widgets) settings_.pinned_widgets=3;
                settings_.pinned_widgets |= 1u<<unsigned(kind);
                settings_.hidden_widgets &= ~(1u<<unsigned(kind));
                widget_cursor_=0;
                widget_view_=WidgetView::List;
                sync_state_from_selection();
                toast_msg_=save_settings_and_state(platform_.data_root(),settings_,session_)?"Image pinned to Home":"Unable to save widget";
                toast_timer_=1.4f;
                platform_.play_sfx("place");
            }
        }
        return;
    }
    if (key(Action::Info)) { edit_image(); return; }
    if (key(Action::Select) || (in.touch_released && in.touch_pos.x>695 && in.touch_pos.y>=278 && in.touch_pos.y<337)) {
        widget_cursor_=widget_cursor_+6<kWidgetCount?widget_cursor_+6:(widget_cursor_<12?12:widget_cursor_%6);
        return;
    }
    if (key(Action::Cancel) || (in.touch_released && in.touch_pos.y < 278)) {
        overlay_ = AppOverlay::None;
        platform_.play_sfx("iisu_close");
        return;
    }
    if (in.touch_released) {
        for (int i = 0; i < 6; ++i) {
            if (widget_rect(i).contains(in.touch_pos.x, in.touch_pos.y)) {
                if(widget_cursor_/6*6+i>=kWidgetCount)return;
                widget_cursor_ = widget_cursor_/6*6+i;
                if (in.touch_pos.y>widget_rect(i).y+90) {
                    InputState toggle{};
                    toggle.pressed=static_cast<uint32_t>(Action::Menu);
                    handle_widget_input(toggle);
                    return;
                }
                activate_widget(settings_.widgets[widget_cursor_]);
                return;
            }
        }
    }
    if (key(Action::Left) || key(Action::Right) || key(Action::Up) || key(Action::Down)) {
        int delta = key(Action::Left) ? -1 : key(Action::Right) ? 1 : 6;
        widget_cursor_ = (widget_cursor_ + delta + kWidgetCount) % kWidgetCount;
        platform_.play_sfx("iisu_menu_nav");
    } else if (key(Action::Confirm)) {
        activate_widget(settings_.widgets[widget_cursor_]);
    } else if (key(Action::Menu) || key(Action::L1) || key(Action::R1)) {
        if (key(Action::Menu)) {
            auto kind = settings_.widgets[widget_cursor_];
            auto bit=1u<<unsigned(kind);
            if(!settings_.pinned_widgets) settings_.pinned_widgets=3;
            if(HomeGrid(settings_).boxes[widget_cursor_].w>0) {
                settings_.hidden_widgets|=bit;
                settings_.pinned_widgets&=~bit;
            } else {
                settings_.hidden_widgets&=~bit;
                settings_.pinned_widgets|=bit;
            }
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
    if (kind==Widget::Gallery && settings_.gallery_image.empty()) ensure_picnic_shots_loaded();
    if (kind==Widget::Image || kind==Widget::Gallery || kind==Widget::Continue || kind==Widget::Return) {
        bool photo=kind==Widget::Image || kind==Widget::Gallery;
        int idx=kind==Widget::Return?return_index_:recent_index_;
        const GameItem* game=(!photo && idx>=0 && idx<int(library_.games.size()))?&library_.games[idx]:nullptr;
        std::string path=game?(game->screenshot_path.empty()?game->hero_path:game->screenshot_path):
            kind==Widget::Image?settings_.widget_image:
            kind==Widget::Gallery && !settings_.gallery_image.empty()?settings_.gallery_image:
            kind==Widget::Gallery && !picnic_shots_.empty()?picnic_shots_[size_t(anim_time_/6)%picnic_shots_.size()].second:"";
        auto tex=get_texture(path);
        draw_soft_shadow(r,16,pal);
        bool gallery=kind==Widget::Gallery && !settings_.gallery_image.empty();
        if (tex) draw_photo(r,tex,gallery?settings_.gallery_anchor:kind==Widget::Image?settings_.image_anchor:4,
                             gallery?settings_.gallery_fill:kind!=Widget::Image || settings_.image_fill);
        else {
            draw_iisu_panel(r,pal,16);
            fitted_art({r.x+16,r.y+14,42,42},get_ui_texture(photo?"iisu_camera":"iisu_flat_rom"));
        }
        renderer_.draw_rect_outline(r,pal.glass_rim,3,14);
        if ((gallery || kind==Widget::Image) && tex) return;
        std::string caption=kind==Widget::Image?(path.empty()?"Add Image":"Image Widget"):
            kind==Widget::Gallery?"Gallery":kind==Widget::Return?"Been a while...":
            (game?"Jump back in!":"Continue");
        if (game && r.w>180) fitted_art({r.x+10,r.y+r.h-66,56,56},cover_or_icon(*game),10);
        caption=fit_label(caption,r.w-36,14);
        float width=std::min(r.w-16,renderer_.measure_text(caption,14,true)+28);
        Rect chip{r.x+r.w-width-10,r.y+r.h-43,width,32};
        renderer_.draw_rect(chip,pal.pill_bg,16);
        renderer_.draw_text(chip.x+width/2,chip.y+7,caption,14,pal.text_primary,TextAlign::Center,true);
        return;
    }
    std::string label, value, detail;
    const char* icon = "home";
    uint32_t color = 0;
    TextureId cover = kInvalidTexture;
    switch (kind) {
        case Widget::Continue: case Widget::Return: case Widget::Image: case Widget::Gallery: return;
        case Widget::Clock: case Widget::Calendar: {
            auto now=std::time(nullptr);
            auto tm=std::localtime(&now);
            char day[48]={},date[48]={};
            if (tm) { std::strftime(day,sizeof day,"%A",tm); std::strftime(date,sizeof date,"%d %B %Y",tm); }
            label=kind==Widget::Calendar?"Calendar":"Clock";
            cover=get_ui_texture("iisu_clock");
            value=kind==Widget::Calendar?day:platform_.telemetry().clock_text;
            detail=date;
            break;
        }
        case Widget::Achievements: {
            label="Trophies"; icon="trophy"; color=0xE79026;
            int earned=0,total=0;
            for (auto& game:library_.games) { earned+=game.trophies_earned; total+=game.trophies_total; }
            value=total?std::to_string(earned)+" / "+std::to_string(total):"Achievements";
            detail="View trophy progress";
            break;
        }
        case Widget::Music: {
            int state=platform_.music_state();
            label="Music";icon="volume";color=0x8866EF;cover=get_ui_texture("music_disc");
            value=state==1?"Pause":state==2?"Resume":state==3?"Check WAV":"Play";
            detail="ux0:data/Home/music.wav";
            break;
        }
        case Widget::Battery: {
            auto tel=platform_.telemetry();
            label=tel.battery_charging?"Charging":"Battery";icon="battery";color=0x1DA886;
            value=std::to_string(tel.battery_percent)+"%";detail="Power level";break;
        }
        case Widget::Weather:label=weather_city_.empty()?"Weather":weather_city_;icon="settings";color=0x398BDD;value=weather_value_;detail="Weather";break;
        case Widget::Alerts:label="Alerts";icon="info";color=0x8976DD;value=std::to_string(notices_.size());detail="Recent events";break;
        case Widget::Shuffle:
            label="Shuffle";icon="gamepad";color=0x5966DD;value="Pick a game";detail="Random game";break;
        case Widget::Tasks: {
            label="Active tasks"; icon="apps"; color=0x366ADF;
            auto progress=scrape_worker_.snapshot();
            value=progress.active?"Artwork sync":silk_worker_.snapshot().downloading_item?"Theme install":"All caught up";
            detail=progress.active?progress.status_text:"Open notifications";
            break;
        }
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
        case Widget::Count: return;
    }
    const Color accent = Color::from_hex(color);
    if (compact) {
        draw_soft_shadow(r,14,pal);
        draw_iisu_panel(r,pal,14);
        if (kind==Widget::Favorites && r.w>=180) {
            int shown=0;
            if(favorites_) for (const auto& g:library_.games) if (g.favorite) {
                fitted_art({r.x+12+49.f*shown,r.y+10,46,46},cover_or_icon(g),9);
                if (++shown==4) break;
            }
            if (!shown) fitted_art({r.x+90,r.y+10,42,42},get_ui_texture("iisu_home"));
            renderer_.draw_text(r.x+14,r.y+68,label,16,pal.text_primary,TextAlign::Left,true);
            renderer_.draw_text(r.x+r.w-14,r.y+70,value,13,pal.text_secondary,TextAlign::Right,true);
        } else {
            if(kind==Widget::System) value=std::to_string(platform_.telemetry().battery_percent)+"%";
            if(kind==Widget::Calendar) value=detail.substr(0,6);
            if(kind==Widget::Tasks) value=scrape_worker_.is_running()?"Syncing":"Idle";
            if(kind==Widget::Achievements) cover=get_ui_texture("iisu_retro");
            if(kind==Widget::Library) cover=get_ui_texture("iisu_apps");
            if(kind==Widget::Clock || kind==Widget::Calendar)
                renderer_.draw_textured_rect({r.x+r.w/2-16,r.y+8,32,32},cover,pal.text_primary);
            else if(cover) fitted_art({r.x+r.w/2-17,r.y+6,34,34},cover);
            else renderer_.draw_textured_rect({r.x+r.w/2-15,r.y+9,30,30},get_icon(icon),accent);
            renderer_.draw_text(r.x+r.w/2,r.y+43,fit_label(value,r.w-10,16),16,pal.text_primary,TextAlign::Center,true);
            renderer_.draw_text(r.x+r.w/2,r.y+72,fit_label(label,r.w-10,13),13,pal.text_secondary,TextAlign::Center,true);
        }
        renderer_.draw_rect_outline(r,pal.glass_rim,2,14);
        return;
    }
    const float pad = compact ? 12 : 18;
    const float sz = compact ? 32 : 46;
    draw_soft_shadow(r, 18, pal);
    if (compact) renderer_.draw_rect(r, pal.card_bg.with_alpha(.97f), 18);
    else draw_iisu_panel(r, pal, 18);
    Rect art{r.x+pad, r.y+pad, sz, sz};
    if (cover) fitted_art(art,cover,10);
    else {
        renderer_.draw_rect(art, accent, 11);
        renderer_.draw_textured_rect({art.x+sz*.21f, art.y+sz*.21f, sz*.58f, sz*.58f}, kind == Widget::Gallery ? get_ui_texture("iisu_camera") : get_icon(icon), {1,1,1,1});
    }
    renderer_.draw_text(art.x+sz+10, art.y+sz*.5f-9, label, compact ? 14 : 16,
                        pal.text_primary, TextAlign::Left, true);
    float size = compact ? 17 : 23;
    renderer_.draw_text(r.x+pad, r.y+(compact ? 59 : 78), fit_label(value, r.w-2*pad, size), size,
                        pal.text_primary, TextAlign::Left, true);
    if (kind==Widget::Playtime && !compact && !most_played_.empty()) {
        int peak=std::max(1,library_.games[most_played_[0]].playtime_seconds);
        for (size_t i=0;i<most_played_.size();i++) {
            float height=3+28.f*library_.games[most_played_[i]].playtime_seconds/peak;
            renderer_.draw_rect({r.x+r.w-89+14*i,r.y+108-height,10,height},pal.accent_start,4);
        }
    }
    if (!compact)
        renderer_.draw_text(r.x+pad, r.y+118, fit_label(detail, r.w-2*pad, 13), 13,
                            pal.text_secondary, TextAlign::Left, true);
}

void LauncherApp::render_widgets(const ThemePalette& pal) {
    if (widget_view_!=WidgetView::List) { widget_modal(pal); return; }
    float dy=38*(1-window_ease(overlay_anim_));
    renderer_.draw_rect({0,0,960,544},{0,0,0,.24f});
    Rect sheet{9,276+dy,942,260};
    renderer_.draw_rect(sheet,pal.bg_top,26);
    draw_iisu_panel(sheet,pal,26);
    fitted_art({28,289+dy,36,36},get_ui_texture("iisu_flat_home"));
    renderer_.draw_text(76,294+dy,"Home widgets",21,pal.text_primary,TextAlign::Left,true);
    draw_keys(905,297+dy,"Select    "+std::to_string(widget_cursor_/6+1)+" / 3",16,pal.text_primary,TextAlign::Right,true);
    static constexpr const char* names[]={"Continue","Favorites","Playtime","Library","System","Gallery",
                                         "Image","Been a while","Clock","Calendar","Trophies","Active tasks","Music","Battery","Shuffle","Weather","Alerts"};
    static constexpr const char* icons[]={"iisu_rom","iisu_home","iisu_flat_retro","iisu_apps","iisu_controller",
        "iisu_camera","iisu_camera","iisu_flat_rom","iisu_clock","iisu_clock","iisu_retro","iisu_bell_icon","music_disc","iisu_battery_80","iisu_rom","iisu_clock","iisu_bell_icon"};
    HomeGrid placement(settings_);
    Rect focus{};
    int first=widget_cursor_/6*6;
    for(int i=first;i<first+6 && i<kWidgetCount;i++) {
        int id=int(settings_.widgets[i]);
        Rect r=widget_rect(i%6);
        r.y+=dy;
        bool pinned=placement.boxes[i].w>0;
        renderer_.draw_rect(r,pal.tile_bg,16);
        auto tex=get_ui_texture(icons[id]);
        if (id==5 || id==6 || id==8 || id==9)
            renderer_.draw_textured_rect({r.x+52,r.y+13,37,37},tex,pal.text_primary);
        else fitted_art({r.x+48,r.y+9,45,45},tex);
        renderer_.draw_text(r.x+r.w/2,r.y+59,names[id],16,pal.text_primary,TextAlign::Center,true);
        renderer_.draw_rect({r.x+14,r.y+89,113,32},pinned?pal.badge_bg:Color::from_hex(0x1464CF),16);
        renderer_.draw_text(r.x+r.w/2,r.y+96,pinned?"Remove":"Add",14,pinned?pal.text_primary:Color{1,1,1,1},TextAlign::Center,true);
        if (i==widget_cursor_) focus=r;
    }
    draw_focus(focus,pal,19);
    draw_keys(480,493+dy,"Triangle   Pin / unpin       Square   Choose photo       L / R   Reorder       Hold and drag on Home",
                        14,pal.text_primary,TextAlign::Center,true);
}

}  // namespace cocoon
