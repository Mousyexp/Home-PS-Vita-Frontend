void LauncherApp::stop_phone(){
#ifdef __vita__
    pairing::stop();
#endif
    if(qr_)renderer_.destroy_texture(qr_);
    qr_=kInvalidTexture;
}
void LauncherApp::start_phone(){
    stop_phone();
#ifdef __vita__
    std::vector<unsigned char> data;
    if(pairing::start(data,qr_side_)){
        qr_=renderer_.create_texture_rgba(qr_side_,qr_side_,data.data());
        if(qr_){pair_message_="Scan within three minutes";return;}
        stop_phone();
    }
#endif
    pair_message_="Connect to Wi-Fi or use Triangle";
}
void LauncherApp::welcome_start(){
    stop_phone();
    auto root=platform_.data_root();
    sort_cards_.clear();welcome_row_.reset(0);welcome_=0;overlay_=AppOverlay::StartMenu;
    welcome_category_=!std::ifstream(root+"/categories.tsv") || categories_.genres;
    welcome_normal_=categories_.normal_roms;
    welcome_builtin_=!std::ifstream(root+"/welcome.done") || bool(std::ifstream(root+"/internal.players"));
    key_ready_=bool(std::ifstream(root+"/iidb.key"));
    pair_message_.clear();
}
void LauncherApp::welcome_input(const InputState& in){
    auto key=[&](Action a){return has_action(in.pressed,a);};
    auto root=platform_.data_root();
    if(welcome_==6){
        if(in.touch_pressed)swipe_x_=in.touch_pos.x;
        float dx=in.touch_released?in.touch_pos.x-swipe_x_:0;
        bool game=key(Action::Right)||dx>55;
        if(game||key(Action::Left)||dx< -55){
            auto& id=library_.games[sort_cards_[sort_index_++]].id;
            (game?categories_.games:categories_.apps).insert(id);
            card_slide_.reset(game?-130:130);
            platform_.play_sfx("select");
        }
        if(sort_index_==sort_cards_.size()||key(Action::Start)){
            if(!categories_.save(root)){welcome_=5;pair_message_="Save failed";return;}
            welcome_=-1;
            if(welcome_category_){welcome_genres_=true;begin_genres();}
            else{std::ofstream(root+"/welcome.done")<<"1";overlay_=AppOverlay::None;}
        }
        return;
    }
#ifdef __vita__
    if(qr_){
        int result=pairing::tick(root);
        if(result){
            stop_phone();
            if(result>0){key_ready_=true;settings_.scrape_source_mode=0;pair_message_="Key saved on this Vita";welcome_=5;}
            else pair_message_="Code expired. Press Cross to retry.";
            return;
        }
    }
#endif
    bool choose=key(Action::Confirm);
    if(key(Action::Cancel)){
        if(qr_){stop_phone();pair_message_.clear();return;}
        if(std::ifstream(root+"/welcome.done")){welcome_=-1;overlay_=AppOverlay::None;return;}
        welcome_=5;return;
    }
    int old=welcome_;
    if(key(Action::Up))welcome_=(old+5)%6;
    if(key(Action::Down))welcome_=(old+1)%6;
    if(in.touch_released && in.touch_pos.x>=61 && in.touch_pos.x<566 && in.touch_pos.y>=117 && in.touch_pos.y<477){
        welcome_=int((in.touch_pos.y-117)/60);
        choose=welcome_==old;
    }
    if(old!=welcome_){
        stop_phone();pair_message_.clear();platform_.play_sfx("navigate");return;
    }
    if(welcome_==4 && key(Action::Menu)){
        stop_phone();std::string value;
        if(platform_.prompt_text_input("Personal iiDB key","",value)){
            if(pairing::save(root,value)){key_ready_=true;settings_.scrape_source_mode=0;pair_message_="Key saved on this Vita";}
            else pair_message_="Check the key and try again";
        }
        return;
    }
    int delta=key(Action::Left)?-1:key(Action::Right)||choose?1:0;
    if(!delta)return;
    switch(welcome_){
        case 0: welcome_category_=!welcome_category_;break;
        case 1: welcome_normal_=!welcome_normal_;break;
        case 2: welcome_builtin_=!welcome_builtin_;break;
        case 3: settings_.theme_mode=static_cast<ThemeMode>((int(settings_.theme_mode)+delta+3)%3);break;
        case 4: if(choose)start_phone();break;
        case 5:{
            if(!choose)return;
            stop_phone();
            if(welcome_builtin_)std::ofstream(root+"/internal.players")<<"1";
            else std::remove((root+"/internal.players").c_str());
            categories_.normal_roms=welcome_normal_;
            categories_.genres=welcome_category_;
            session_.active_folder_id.clear();session_.selected_index=0;session_.docket_expanded=false;
            focus_on_dock_=false;
            load_or_scan_library(false);rebuild_active_list();update_widget_stats();persist_state();
            if(!categories_.save(root)){pair_message_="Could not save your library";return;}
            sort_cards_.clear();sort_index_=0;
            for(int j=0;j<int(library_.games.size());++j){
                auto& g=library_.games[j];
                if(g.platform==PlatformKind::Homebrew && !categories_.apps.count(g.id) && !categories_.games.count(g.id))sort_cards_.push_back(j);
            }
            if(!sort_cards_.empty()){welcome_=6;card_slide_.reset(100);return;}
            welcome_=-1;
            if(welcome_category_){welcome_genres_=true;begin_genres();}
            else{std::ofstream(root+"/welcome.done")<<"1";overlay_=AppOverlay::None;}
            break;
        }
    }
}
void LauncherApp::welcome_render(const ThemePalette& pal){
    draw_iisu_backdrop(pal,"detail",1);
    if(welcome_==6){
        card_slide_.step(0,320,31,frame_dt_);
        float x=480+card_slide_.value;
        auto& g=library_.games[sort_cards_[sort_index_]];
        renderer_.draw_text(480,40,"Sort homebrew   "+std::to_string(sort_index_+1)+" / "+std::to_string(sort_cards_.size()),25,pal.text_primary,TextAlign::Center,true);
        draw_iisu_panel({x-177,100,354,315},pal,28);
        fitted_art({x-99,135,198,198},cover_or_icon(g),24);
        renderer_.draw_text(x,357,fit_label(g.title,321,21),21,pal.text_primary,TextAlign::Center,true);
        renderer_.draw_text(480,459,"Left   Apps       /       Start   Skip       /       Right   Games",19,pal.text_primary,TextAlign::Center,true);
        return;
    }
    welcome_row_.step(float(welcome_),390,35,frame_dt_);
    draw_iisu_panel({34,28,892,488},pal,32);
    renderer_.draw_text(70,57,"Welcome to Home",31,pal.text_primary,TextAlign::Left,true);
    renderer_.draw_text(887,67,std::to_string(library_.games.size())+" titles found",16,pal.text_secondary,TextAlign::Right,true);
    const char* labels[]={"Organize games","Older ROMs","Retro players","Appearance","iiDB artwork",welcome_category_?"Choose categories":"Open Home"};
    const char* values[]={welcome_category_?"Category":"System",welcome_normal_?"Show individually":"Retro folder",welcome_builtin_?"Built-in cores":"Existing players",theme_mode_name(settings_.theme_mode),key_ready_?"Key saved":"Connect phone",">"};
    for(int i=0;i<6;++i){
        Rect row{61+12*std::max(0.f,1.f-std::abs(welcome_row_.value-i)),117.f+i*60,505,52};
        if(i==welcome_)draw_cocoon_row_selection(row,pal.accent_start,pal,22);
        else renderer_.draw_rect(row,pal.tile_bg,22);
        auto ink=pal.text_primary;
        renderer_.draw_text(row.x+19,row.y+15,labels[i],17,ink,TextAlign::Left,true);
        renderer_.draw_text(row.x+484,row.y+16,values[i],16,ink,TextAlign::Right,true);
    }
    if(qr_){
        renderer_.draw_textured_rect({float(739-qr_side_/2),120,float(qr_side_),float(qr_side_)},qr_,{1,1,1,1});
        renderer_.draw_text(739,377,"Use the same trusted Wi-Fi",16,pal.text_primary,TextAlign::Center,true);
    }else{
        const char* tips[]={welcome_category_?"Tick the folders you want, then choose games for each. Pin individual titles with Triangle in Games or Apps.":"Group games by console and add your own folders later.", "By default, pre-DS games live in Retro, grouped by system. Text search still finds them.", "Play NES, SNES, Genesis, SMS, Game Gear, GB, GBC and GBA in Home. Per-game choices take priority.", "Choose Light, Dark or OLED. You can change colors and layout in Settings later.", "Press Cross to show a phone QR code, or Triangle to type a key. Skip to use the other scrapers.", "You can reopen this screen in Settings. Square opens game details and Cross starts playing."};
        auto logo=get_ui_texture("home_mark");
        if(logo)fitted_art({664,142,150,126},logo,20);
        draw_wrapped_text(609,293,268,tips[welcome_],17,pal.text_primary,6);
    }
    if(!pair_message_.empty())renderer_.draw_text(739,436,pair_message_,14,pal.accent_start,TextAlign::Center,true);
    draw_keys(71,483,"Confirm Choose    Up/Down Move    Cancel Back",14,pal.text_secondary);
}
