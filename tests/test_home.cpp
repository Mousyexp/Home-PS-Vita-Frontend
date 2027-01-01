// Exercise production launcher input, rendering and persistence without a display or Vita APIs.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include "ui/launcher_app.hpp"
#include "render/rounded_strip.hpp"
#include "data/state_store.hpp"

using namespace cocoon;
namespace fs = std::filesystem;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#expr); std::exit(1); } } while (0)

namespace cocoon {
// Art decoding runs in the background. Layout tests use mock texture handles.
bool load_png_rgba(const std::string& path, ImageRGBA& image) {
    if (path.find("broken")!=std::string::npos) return false;
    image.width=image.height=64;
    image.pixels.assign(64*64*4,255);
    return true;
}
}

struct TestPlatform : IPlatform {
    std::string root;
    std::string sound;
    std::string launched;
    InputState next{};
    bool enabled = true;
    bool fail_launch = false;
    bool init() override { return true; }
    void shutdown() override {}
    void poll_input(InputState& input, float) override { input = next; next = {}; }
    SystemTelemetry telemetry() override { return {}; }
    std::string asset_root() const override { return "assets"; }
    std::string data_root() const override { return root; }
    bool is_vita_hardware_build() const override { return false; }
    void play_sfx(const std::string& s) override {
        CHECK(fs::is_regular_file("assets/audio/sfx/" + s + ".wav"));
        if (enabled) sound = s;
    }
    void set_sound_enabled(bool on) override { enabled = on; }
    bool prompt_text_input(const std::string&, const std::string&, std::string& value) override {
        value = "Gravity Drift";
        return true;
    }
    bool open_friends() override { CHECK(false); return false; }
    ReturnPluginStatus detect_return_plugin() override { return ReturnPluginStatus::None; }
    LaunchResult launch_game(const GameItem& item, bool mock) override {
        CHECK(mock);
        if (fail_launch) return {false,false,"","Test launch rejected"};
        launched = item.title;
        return {true,true,"test",""};
    }
};

struct Display : IRenderer {
    std::set<std::string> labels;
    std::vector<std::string> paths{""};
    std::set<std::string> art;
    int clips = 0;
    float dashboard_alpha = 0;
    const char* backend_name() const override { return "Test"; }
    bool init(const std::string&) override { return true; }
    void shutdown() override {}
    void begin_frame(Color) override { labels.clear(); art.clear(); dashboard_alpha = 0; }
    void end_frame() override { CHECK(clips == 0); }
    TextureId create_texture_rgba(int w,int h,const uint8_t* data) override {
        CHECK(w>0 && h>0 && data);
        paths.push_back("decoded");
        return TextureId(paths.size()-1);
    }
    TextureId load_texture_png(const std::string& path) override {
        if (!fs::is_regular_file(path)) return 0;
        paths.push_back(path);
        return static_cast<TextureId>(paths.size()-1);
    }
    void destroy_texture(TextureId id) override { CHECK(id<paths.size() && !paths[id].empty()); paths[id].clear(); }
    bool supports_gpu_blur() const override { return false; }
    bool begin_blur_capture() override { return false; }
    void end_blur_capture_and_blur(float) override {}
    void draw_rect(Rect,Color,float) override {}
    void draw_gradient_rect(Rect,Color,Color,float) override {}
    void draw_rect_outline(Rect,Color,float,float) override {}
    void draw_textured_rect(Rect,TextureId id,Color,float) override { CHECK(!paths.at(id).empty()); art.insert(paths.at(id)); }
    void draw_glass_panel(Rect,Color,Color,float,SurfaceMaterial) override {}
    void draw_quad_perspective(const Vec2*,TextureId,Color) override {}
    float measure_text(std::string_view s,float size,bool) override { return size * .52f * s.size(); }
    void draw_text(float,float,std::string_view text,float,Color tint,TextAlign,bool) override {
        if (text == "Home widgets") dashboard_alpha = tint.a;
        labels.emplace(text);
    }
    void push_clip(Rect) override { ++clips; }
    void pop_clip() override { CHECK(--clips >= 0); }
};

static void verify_strips() {
    for (Rect r : {Rect{8,5,220,62},Rect{0,0,20,20},Rect{2,7,10,26}}) {
        for (float radius : {0.f, 3.f, 12.f, 150.f}) {
            std::vector<Vec2> strip;
            auto emit = [&](float x,float y) {
                CHECK(r.contains(x,y));
                strip.push_back({x,y});
            };
            rounded::fill(r,radius,emit);
            CHECK(strip.size()==rounded::fill_count);
            for (size_t i=0;i<strip.size();i+=2) {
                CHECK(strip[i].x <= strip[i+1].x && strip[i].y==strip[i+1].y);
                if (i) CHECK(strip[i].y >= strip[i-2].y);
            }
            strip.clear();
            rounded::outline(r,radius,2,emit);
            CHECK(strip.size()==rounded::outline_count);
            for (size_t i=0;i<2;++i) {
                CHECK(strip[i].x == strip[strip.size()-2+i].x);
                CHECK(strip[i].y == strip[strip.size()-2+i].y);
            }
        }
    }
}

static void verify_motion() {
    // All three damping regimes should give the same pose at 30, 60 and 120 Hz.
    for (float damping : {32.f,40.f,54.f}) {
        Spring1D a,b,c;
        a.reset(280); b.reset(280); c.reset(280);
        for (int i=0;i<15;++i) {
            a.step(54,400,damping,1.f/30);
            for (int j=0;j<2;++j) b.step(54,400,damping,1.f/60);
            for (int j=0;j<4;++j) c.step(54,400,damping,1.f/120);
            CHECK(std::abs(a.value-b.value) < .002f && std::abs(a.value-c.value) < .002f);
        }
    }
    CHECK(window_ease(-1) == 0 && window_ease(2) == 1);
    for (int i=0;i<60;++i) CHECK(window_ease(i/60.f) <= window_ease((i+1)/60.f));
}

static void verify_windows(TestPlatform& platform) {
    // Check an actual draw per overlay, rather than only testing the preloader.
    using W = AppOverlay;
    const std::pair<W,const char*> expected[] = {
        {W::GameInfo,"detail_"}, {W::StartMenu,"card_"}, {W::ItemMenu,"card_"},
        {W::Settings,"dots_"}, {W::AppDrawer,"apps_hero_"}, {W::BlurPoc,"detail_"},
        {W::MockRunningGame,"card_"}, {W::Presets,"layout_"}, {W::LogPod,"detail_"},
        {W::PicnicPod,"detail_"}, {W::QuickSettings,"card_"}, {W::Search,"keyboard"},
        {W::PlayerPicker,"controller"}, {W::ScanSettings,"platforms_"}, {W::Diagnostics,"source_"},
        {W::SilkPod,"theme_"}, {W::Scrape,"source_"}, {W::Widgets,"flat_home"}
    };
    static_assert(std::size(expected) == static_cast<int>(W::Widgets));
    for (int theme : {0,1,2}) {
        for (auto [view,key] : expected) {
            Display display;
            StartupOptions opts;
            opts.force_theme = theme;
            opts.force_overlay = static_cast<int>(view);
            opts.screenshot_path = "test";
            opts.screenshot_after_frames = 100;
            LauncherApp app(platform,display);
            CHECK(app.init(opts));
            for (int f=0;f<3;++f) CHECK(app.tick_and_render(1.f/60));
            std::string path = std::string("assets/ui/iisu_") + key;
            if (path.back() == '_') path += theme == 1 ? "light" : "dark";
            if(view==W::StartMenu || view==W::Settings) CHECK(display.art.count("assets/ui/home_mark.png"));
            CHECK(display.art.count(path + ".png"));
        }
    }
}

#include "platform/music_stream.hpp"
int main() {
    {
        MusicStream stream;
        CHECK(!stream.open("assets/ui/music_disc.png"));
        CHECK(stream.open("assets/audio/sfx/navigate.wav"));
        int16_t samples[512];size_t total=0;
        while(stream.ready()) total+=stream.read(samples,512);
        CHECK(total>512 && !stream.ready());
    }
    {
        Categories c;
        LibraryData lib;
        FolderItem f;f.id="smart_psvita";
        for(int i=0;i<15;i++){
            GameItem g;g.id="game:"+std::to_string(i);g.platform=PlatformKind(i);g.genre="Racing";
            lib.games.push_back(g);
            if(!i)f.item_ids.push_back(g.id);
        }
        lib.folders.push_back(f);
        std::string id;
        std::vector<GameItem> out;
        c.genres=true;c.build(lib,id,out);
        CHECK(out.size()==1 && out.front().title=="Retro");
        id=Categories::key(45,"");c.build(lib,id,out);
        CHECK(out.size()==8);
        for(auto& g:out)CHECK(g.is_folder && Categories::old(g.platform));
        id=Categories::retro_id(PlatformKind::Gba);c.build(lib,id,out);
        CHECK(out.size()==1 && out.front().platform==PlatformKind::Gba);
        id.clear();c.normal_roms=true;c.build(lib,id,out);CHECK(out.empty());
        c.singles.insert("game:0");c.build(lib,id,out);CHECK(out.size()==1 && out[0].id=="game:0");
        c.normal_roms=false;
        CHECK(Categories::old(PlatformKind::Gba) && Categories::old(PlatformKind::Snes));
        CHECK(Categories::detect("")==59 && Categories::detect("Role-Playing")==4);
        c.genres=false;
        for(int k=0;k<Categories::count;k++){
            CHECK(fs::exists("assets/categories/"+std::to_string(k)+".png"));
            c.assignments["game:0"]=k;c.pinned[f.id]={k};
            id=f.id;c.build(lib,id,out);
            CHECK(out.size()==1 && out[0].is_folder && c.icon(out[0].folder_id)==k);
            id=out[0].folder_id;c.build(lib,id,out);
            CHECK(out.size()==1 && out[0].id=="game:0" && Categories::parent(id)==f.id);
        }
    }
    {
        LibraryData lib;
        FolderItem f;f.id="large";
        for(int i=0;i<2048;++i){
            GameItem game;game.id=std::to_string(i);
            lib.games.push_back(game);
            f.item_ids.push_back(std::to_string(2047-i));
        }
        f.item_ids.push_back("absent");
        f.item_ids.push_back("12");
        lib.folders.push_back(f);
        auto items=lib.items_in_folder(f.id);
        CHECK(items.size()==2049 && items.back()->id=="12");
        for(int i=0;i<2048;++i)CHECK(items[i]==&lib.games[2047-i]);
    }
    {
        struct MaskTest:Display {
            TextureId create_texture_rgba(int w,int h,const uint8_t* data)override{
                CHECK(w==16 && h==16);
                for(int i=0;i<256;++i){
                    CHECK(data[4*i]==255 && data[4*i+1]==255 && data[4*i+2]==255);
                    CHECK(data[4*i+3]==i);
                }
                return 1;
            }
        } display;
        uint8_t mask[256];
        for(int i=0;i<256;++i)mask[i]=uint8_t(i);
        CHECK(display.create_coverage(16,16,mask)==1);
    }
    verify_strips();
    verify_motion();
    for(unsigned mask=1;mask<(1u<<kWidgetCount);mask++) {
        LauncherSettings options;
        options.pinned_widgets=mask;
        options.image_size=options.gallery_size=2;
        options.widget_cells.fill(24);
        HomeGrid grid(options);
        CHECK(grid.capacity>0);
        for(int i=0;i<kWidgetCount;i++) {
            auto r=grid.boxes[i];
            CHECK((r.w>0)==bool(mask&(1u<<i)));
            CHECK(r.x+r.w<=950 && r.y+r.h<=462);
            for(int j=0;j<i && r.w>0;j++) {
                auto q=grid.boxes[j];
                CHECK(r.x>=q.x+q.w || q.x>=r.x+r.w || r.y>=q.y+q.h || q.y>=r.y+r.h);
            }
        }
    }
    TestPlatform platform;
    Display display;
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    platform.root = (fs::temp_directory_path() / ("cocoon-home-" + std::to_string(id))).string();
    CHECK(fs::create_directory(platform.root));
    for (bool top:{false,true}) for(bool iisu:{false,true}) {
        auto dock=dock_rect(top);
        CHECK(dock.x+dock.w/2==480 && dock.y>=0 && dock.y+dock.h<=544);
        for(int i=0;i<dock_count(iisu);++i){
            float cx=dock.x+(i+.5f)*dock.w/dock_count(iisu);
            CHECK(dock_hit(dock,{cx,dock.y+dock.h/2},iisu)==i);
        }
    }
    CHECK(dock_hit(dock_rect(true), {300,36}) == 0);
    CHECK(dock_hit(dock_rect(false), {660,508}) == 4);
    CHECK(dock_hit(dock_rect(false), {250,508}) == -1);
    for (int n = 1; n <= 35; ++n) {
        for (int i = 0; i < n; ++i) {
            int down = move_row(i,n,6,1);
            CHECK(down >= 0 && down < n && down%6 == i%6);
            CHECK(move_row(down,n,6,-1) == i);
        }
    }
    for (int pct=0; pct <= 100; ++pct) {
        for (bool charging : {false,true})
            CHECK(fs::is_regular_file(std::string("assets/ui/")+battery_art(pct,charging)+".png"));
    }
    GameItem hb;
    hb.platform = PlatformKind::Homebrew;
    CHECK(on_shelf(hb,Shelf::Apps) && !on_shelf(hb,Shelf::Games));
    CHECK(!on_shelf(hb,Shelf::Favorites) && !on_shelf(hb,Shelf::Trophies));
    LauncherSettings config;
    SavedSessionState state;
    {
        LauncherApp app(platform,display);
        CHECK(app.init({}));
        auto step = [&](Action a = Action::None) {
            platform.next.pressed = static_cast<uint32_t>(a);
            CHECK(app.tick_and_render(1.f/60));
        };
        auto tap = [&](float x, float y) {
            platform.next.touch_pressed = true;
            platform.next.touch_down = true;
            platform.next.touch_pos = {x,y};
            step();
            platform.next.touch_released = true;
            platform.next.touch_pos = {x,y};
            step();
        };
        for (int frame = 0; frame < 70; ++frame) step();
        CHECK(display.labels.count("Welcome to Home") && display.labels.count("Category"));
        step(Action::Up);step(Action::Confirm);
        CHECK(display.labels.count("Left   Apps       /       Start   Skip       /       Right   Games"));
        step(Action::Left);
        if(display.labels.count("Left   Apps       /       Start   Skip       /       Right   Games"))step(Action::Start);
        CHECK(display.labels.count("Choose your genres"));
        step(Action::Cancel);step(Action::Down);step(Action::Right);
        CHECK(display.labels.count("System"));
        step(Action::Up);step(Action::Confirm);
        if(display.labels.count("Left   Apps       /       Start   Skip       /       Right   Games"))step(Action::Start);
        CHECK(fs::exists(platform.root+"/welcome.done"));
        for(int i=0;i<35;i++)step();
        for (const auto& slot : kIisuDock) {
            CHECK(display.art.count(std::string("assets/ui/")+slot.texture+".png"));
            CHECK(fs::exists(std::string("assets/ui/")+slot.selected+".png"));
        }
        CHECK(display.labels.count("86/128GB used"));
        int wallpapers=0;
        for(const auto& path:display.paths) if(path.find("/wallpaper_")!=std::string::npos) ++wallpapers;
        CHECK(wallpapers==1);
        int system_tiles=0;
        for(const auto& path:display.paths)if(path.find("/iisu_system_")!=std::string::npos)++system_tiles;
        CHECK(system_tiles==14);
        for(const auto& path:display.paths){
            CHECK(path.find("/iisu_platforms_")==std::string::npos);
            CHECK(path.find("/iisu_stack_")==std::string::npos);
            CHECK(path.find("/iisu_source_")==std::string::npos);
        }
        CHECK(display.labels.count("Continue") && display.labels.count("Favorites"));
        step(Action::Start);step(Action::Select);
        CHECK(display.labels.count("By system"));
        step(Action::R1);CHECK(display.labels.count("2 / 5"));
        step(Action::Info);
        for(int j=0;j<35;j++)step();
        CHECK(display.labels.count("Choose your genres"));
        step(Action::Confirm);step(Action::Right);step(Action::Confirm);
        step(Action::Start);CHECK(display.labels.count("Choose games for Action"));
        CHECK(!display.labels.count("Chrono Epoch") && display.labels.count("Gravity Drift"));
        step(Action::Confirm);step(Action::Start);
        CHECK(display.labels.count("Choose games for Rhythm"));
        step(Action::Confirm);step(Action::Start);
        for(int j=0;j<35;j++)step();
        Categories saved;saved.load(platform.root);CHECK(saved.genres && saved.configured);
        CHECK(saved.pinned[""].size()==2 && saved.groups.at(0)==saved.groups.at(1) && saved.groups.at(0).size()==1);
        step(Action::Start);step(Action::Select);CHECK(display.labels.count("By genre"));
        step(Action::Info);for(int j=0;j<35;j++)step();
        saved.load(platform.root);CHECK(!saved.genres);
        step(Action::Right);step(Action::Confirm);
        for(int j=0;j<35;j++)step();
        step(Action::Start);step(Action::Select);
        tap(850,220);tap(850,220);tap(850,220);tap(850,220);
        tap(600,110);CHECK(display.labels.count("GameCube"));
        step(Action::Confirm);
        saved.load(platform.root);
        CHECK(saved.enabled("smart_psvita",63));
        CHECK(saved.assignments.at("PCSA00011")==63);
        SavedSessionState nested; LauncherSettings snapshot;
        CHECK(load_settings_and_state(platform.root,snapshot,nested));
        CHECK(nested.active_folder_id=="cat:63:smart_psvita");
        step(Action::Cancel);
        CHECK(load_settings_and_state(platform.root,snapshot,nested));
        CHECK(nested.active_folder_id=="smart_psvita");
        step(Action::Confirm);
        CHECK(load_settings_and_state(platform.root,snapshot,nested));
        CHECK(nested.active_folder_id=="cat:63:smart_psvita");
        step(Action::Start);step(Action::Select);step(Action::Select);
        step(Action::Start);step(Action::Select);
        tap(850,220);tap(850,220);tap(850,220);tap(850,220);tap(600,110);
        step(Action::Menu);
        saved.load(platform.root);
        CHECK(!saved.enabled("smart_psvita",63) && saved.assignments.empty());
        step(Action::Cancel);step(Action::Left);
        tap(300,508);
        CHECK(display.labels.count("Home widgets") && platform.sound=="iisu_open");
        step(Action::Select);step(Action::Select);
        CHECK(display.labels.count("Music") && display.labels.count("Battery") && display.labels.count("Shuffle"));
        tap(857,380);
        CHECK(display.labels.count("Music"));
        step(Action::Select);
        step(Action::R1);
        step(Action::Menu);
        CHECK(load_settings_and_state(platform.root,config,state));
        CHECK(config.widgets[0]==Widget::Favorites && config.widgets[1]==Widget::Continue);
        CHECK(widget_hidden(config,Widget::Continue));
        CHECK(display.dashboard_alpha > 0 && display.dashboard_alpha < 1);
        step(Action::Cancel);
        CHECK(display.dashboard_alpha > 0 && display.dashboard_alpha < 1);
        for (int frame = 0; frame < 10; ++frame) step();
        CHECK(display.dashboard_alpha == 0);
        CHECK(!display.labels.count("Playtime") && !display.labels.count("Continue"));
        CHECK(display.art.count("assets/ui/home_mark.png"));
        CHECK(display.art.count("assets/ui/key_square.png"));
        CHECK(display.art.count("assets/ui/key_start.png"));
        // Lift the wide favorites card, move to the bottom row and verify saved cells.
        for(int i=0;i<34;i++) {
            platform.next.touch_pressed=i==0;
            platform.next.touch_down=true;
            platform.next.touch_pos={336,126};
            step();
        }
        CHECK(platform.sound=="pickup");
        platform.next.touch_released=true;
        platform.next.touch_pos={74,390};
        step();
        CHECK(load_settings_and_state(platform.root,config,state));
        CHECK(config.widget_cells[int(Widget::Favorites)]==17);
        CHECK(HomeGrid(config).boxes[0].y==338);
        tap(74,390);
        CHECK(display.labels.count("Favorites") && platform.sound=="iisu_open_apps");
        step(Action::Cancel);
        CHECK(platform.sound=="iisu_exit_apps");
        platform.next.touch_pressed=platform.next.touch_down=true;
        platform.next.touch_pos={330,508}; step();
        platform.next.touch_down=true; platform.next.touch_pos={390,508}; step();
        CHECK(!display.labels.count("Apps"));
        platform.next.touch_released=true; platform.next.touch_pos={390,508}; step();
        CHECK(display.labels.count("Apps"));
        CHECK(display.labels.count("2 titles") && !display.labels.count("Chrono Epoch"));
        step(Action::Right);
        CHECK(platform.sound=="iisu_menu_nav");
        step(Action::Info);
        CHECK(display.labels.count("Game Info"));
        step(Action::Cancel);
        CHECK(display.labels.count("Apps"));
        step(Action::Cancel);
        tap(480,508);
        CHECK(display.labels.count("Games"));
        step(Action::Info);
        CHECK(display.labels.count("My review    Unrated"));
        step(Action::Up);
        CHECK(display.labels.count("My review    1 / 5"));
        step(Action::Right);
        CHECK(display.labels.count("Media"));
        step(Action::Cancel);
        CHECK(display.labels.count("Games"));
        step(Action::Info);
        CHECK(display.labels.count("My review    1 / 5"));
        step(Action::Cancel);
        step(Action::Confirm);
        CHECK(!platform.launched.empty() && platform.sound=="iisu_game");
        step(Action::Cancel);
        CHECK(load_settings_and_state(platform.root,config,state));
        const auto previous_id = state.last_launched_id;
        platform.fail_launch = true;
        tap(480,508); step(Action::Right); step(Action::Confirm);
        CHECK(display.labels.count("Test launch rejected"));
        CHECK(load_settings_and_state(platform.root,config,state));
        CHECK(state.last_launched_id == previous_id);
        platform.fail_launch = false;
        step(Action::Cancel); step(Action::Cancel);
        tap(570,508);
        CHECK(display.labels.count("Trophies"));
        step(Action::Confirm);
        CHECK(display.labels.count("Achievements"));
        step(Action::Cancel); step(Action::Cancel); step(Action::Cancel);
        tap(140,28);
        CHECK(display.labels.count("Notifications"));
        step(Action::Menu);
        CHECK(display.labels.count("No new notifications"));
        step(Action::Cancel);
        tap(660,508);
        CHECK(platform.sound=="iisu_open_apps");
        for (int i=0;i<16;++i) step();
        CHECK(display.labels.count("9 results"));
        platform.next.typed_chars="Chrono Epoch";step();
        CHECK(display.labels.count("1 result") && display.labels.count("Chrono Epoch"));
        tap(750,54);
        CHECK(display.labels.count("9 results"));
        tap(750,54);
        CHECK(display.labels.count("1 result") && display.art.count("assets/ui/iisu_clear.png"));
        tap(750,54);
        CHECK(display.art.count("assets/ui/iisu_keyboard.png"));
        tap(225,112);
        CHECK(display.labels.count("3 results"));
        tap(130,112);
        step(Action::R1);
        CHECK(platform.sound=="iisu_key_click");
        step(Action::Cancel);
        CHECK(platform.sound=="iisu_exit_apps");
        step(Action::Right);
        step(Action::Confirm);
        CHECK(display.labels.count("Home widgets"));
        step(Action::Right);  // saved order is Favorites, Continue, Playtime
        step(Action::Confirm);
        CHECK(!display.labels.count("Game Info") && !platform.launched.empty());
        step(Action::Cancel); tap(300,508); tap(400,380);
        CHECK(display.labels.count("Log"));
        step(Action::Down);
        CHECK(platform.sound=="log_cursor");
        step(Action::Confirm);
        CHECK(display.labels.count("Activity Log"));
        step(Action::Cancel); step(Action::Cancel); step(Action::Cancel);
        tap(300,508);
        tap(857,380);
        CHECK(display.labels.count("Picnic"));
        step(Action::Confirm);
        CHECK(platform.sound=="picnic_select");
        step(Action::Cancel); step(Action::Cancel);
        tap(300,508); tap(703,380);
        CHECK(platform.sound=="status_open");
        step(Action::Cancel);
        tap(300,508); tap(550,380);
        CHECK(display.labels.count("Apps"));
        step(Action::Cancel);
        step(Action::Start); step(Action::Up); step(Action::Up); step(Action::Confirm);
        step(Action::Up);step(Action::Up);step(Action::Confirm);
        saved.load(platform.root);CHECK(saved.normal_roms);
        step(Action::Confirm);saved.load(platform.root);CHECK(!saved.normal_roms);
        step(Action::Up); step(Action::Up); step(Action::Right);
        CHECK(display.labels.count("Classic"));
        step(Action::Cancel);
        CHECK(display.art.count("assets/ui/pod_silk.png"));
    }
    CHECK(load_settings_and_state(platform.root,config,state));
    CHECK(!config.iisu_dock && config.widgets.front()==Widget::Favorites);
    CHECK(widget_hidden(config,Widget::Continue));
    CHECK(!state.last_launched_id.empty());
    {
        config.iisu_dock = true;
        config.dock_on_top = true;
        config.sound_enabled = false;
        config.theme_mode = ThemeMode::Oled;
        CHECK(save_settings_and_state(platform.root,config,state));
        platform.sound.clear();
        LauncherApp app(platform,display);
        CHECK(app.init({}));
        for (int i=0; i<70; ++i) CHECK(app.tick_and_render(1.f/60));
        CHECK(!display.labels.count("Playtime") && !display.labels.count("Continue"));
        platform.next.touch_pressed = true;
        platform.next.touch_pos = {300,36};
        CHECK(app.tick_and_render(1.f/60));
        platform.next.touch_released = true;
        platform.next.touch_pos = {300,36};
        CHECK(app.tick_and_render(1.f/60));
        CHECK(display.labels.count("Home widgets"));
        CHECK(platform.sound.empty());
    }
    {
        std::ofstream corrupt(platform.root+"/state.ini");
        corrupt << "widget_0=3\nwidget_1=3\n";
    }
    CHECK(load_settings_and_state(platform.root,config,state));
    CHECK(config.widgets==LauncherSettings{}.widgets && config.iisu_dock && !config.hidden_widgets);
    verify_windows(platform);
    {
        TestPlatform p;
        p.root=platform.root+"/images";
        fs::create_directories(p.root+"/widgets");
        auto path=p.root+"/widgets/my photo.png";
        fs::copy_file("assets/ui/iisu_camera.png",path);
        StartupOptions capture;
        capture.screenshot_path="test";
        capture.screenshot_after_frames=500;
        LauncherApp app(p,display);
        CHECK(app.init(capture));
        auto step=[&](Action a=Action::None) {
            p.next.pressed=static_cast<uint32_t>(a);
            CHECK(app.tick_and_render(1.f/60));
        };
        for(int i=0;i<80;i++) step();
        p.next.touch_pressed=p.next.touch_down=true; p.next.touch_pos={300,508}; step();
        p.next.touch_released=true; p.next.touch_pos={300,508}; step();
        step(Action::Select);
        CHECK(display.labels.count("Calendar") && display.labels.count("Clock"));
        step(Action::Info);
        CHECK(display.labels.count("Add Image Widget"));
        step(Action::Confirm);
        CHECK(display.labels.count("Position image"));
        step(Action::Left); step(Action::R1); step(Action::Info); step(Action::Confirm);
        LauncherSettings saved;
        SavedSessionState state;
        CHECK(load_settings_and_state(p.root,saved,state));
        CHECK(saved.widgets.front()==Widget::Image && saved.image_size==1 && saved.image_anchor==3 && !saved.image_fill);
        CHECK(fs::equivalent(saved.widget_image,path));
        step(Action::Select);
        step(Action::Info);
        step(Action::Confirm); step(Action::Confirm);
        CHECK(load_settings_and_state(p.root,saved,state));
        CHECK(saved.widgets[0]==Widget::Gallery && saved.widgets[1]==Widget::Image);
        CHECK(fs::equivalent(saved.gallery_image,path) && saved.gallery_fill && !saved.image_fill);
        app.shutdown();
        LauncherApp restored(p,display);
        CHECK(restored.init(capture));
        for (int i=0;i<80;i++) CHECK(restored.tick_and_render(1.f/60));
        p.next.touch_pressed=p.next.touch_down=true; p.next.touch_pos={570,252}; restored.tick_and_render(1.f/60);
        p.next.touch_released=true; p.next.touch_pos={570,252}; restored.tick_and_render(1.f/60);
        CHECK(display.art.count("assets/ui/key_square.png") && display.art.count("assets/ui/key_triangle.png") && display.labels.count("   Change image      ") && display.art.count(path));
    }
    CHECK(ui_clip("folder_open")=="iisu_open" && ui_clip("iisu_menu_nav")=="navigate");
    {
        TestPlatform p;
        p.root=platform.root+"/strip";
        fs::create_directory(p.root);
        FolderItem folder;
        folder.smart=false;
        folder.id="custom_strip";
        folder.name="Scrolling";
        auto lib=build_mock_library("assets");
        for (auto& g:lib.games) folder.item_ids.push_back(g.id);
        CHECK(folder.item_ids.size()>14);
        CHECK(save_custom_folders(p.root,{folder}));
        SavedSessionState st;
        st.active_folder_id=folder.id;
        LauncherSettings opts;
        CHECK(save_settings_and_state(p.root,opts,st));
        std::ofstream(p.root+"/welcome.done")<<"1";
        LauncherApp app(p,display);
        CHECK(app.init({}));
        auto tick=[&](){CHECK(app.tick_and_render(1.f/60));};
        for(int i=0;i<80;i++) tick();
        for(int i=0;i<35;i++) {
            p.next.touch_pressed=i==0;
            p.next.touch_down=true;
            p.next.touch_pos={140,280};
            tick();
        }
        CHECK(p.sound=="pickup");
        p.next.touch_released=true;
        p.next.touch_pos={276,280};
        tick();
        auto meta=load_user_meta(p.root);
        CHECK(meta.folder_order.at(folder.id).at(2)==folder.item_ids[0]);
        CHECK(p.launched.empty());
        for(int i=0;i<6;i++) {p.next.pressed=static_cast<uint32_t>(Action::Right); tick();}
        for(int i=0;i<60;i++) tick();
        CHECK(display.labels.count(lib.games[14].title));
        app.shutdown();
        st.selected_index=2;
        CHECK(save_settings_and_state(p.root,opts,st));
        LauncherApp reopened(p,display);
        CHECK(reopened.init({}));
        for (int i=0;i<60;i++) CHECK(reopened.tick_and_render(1.f/60));
        CHECK(display.labels.count(lib.games[0].title));
    }
    {
        TestPlatform p;
        p.root=platform.root+"/rapid";
        fs::create_directory(p.root);
        FolderItem f;
        f.id="custom_rapid"; f.name="Rapid"; f.smart=false;
        auto lib=build_mock_library("assets");
        for (int i=0;i<512;i++) f.item_ids.push_back(lib.games[i%lib.games.size()].id);
        CHECK(save_custom_folders(p.root,{f}));
        SavedSessionState state;
        state.active_folder_id=f.id;
        CHECK(save_settings_and_state(p.root,LauncherSettings{},state));
        Display screen;
        std::ofstream(p.root+"/welcome.done")<<"1";
        LauncherApp app(p,screen);
        CHECK(app.init({}));
        auto frame=[&](Action a,int i) {
            p.next.pressed=static_cast<uint32_t>(a);
            CHECK(app.tick_and_render(i%41==0?.080f:i%3==0?.033f:.016f));
        };
        for(int i=0;i<70;i++) frame(Action::None,i);
        for(int i=0;i<4096;i++) frame(i%512<256?Action::Right:Action::Left,i);
        for(int i=0;i<120;i++) frame(Action::None,i);
        CHECK(screen.labels.count(lib.games.front().title));
        CHECK(p.launched.empty());
        for (int i=0;i<400;i++) {
            p.next.touch_pressed=p.next.touch_down=true;
            p.next.touch_pos={i%2?40.f:920.f,266};
            frame(Action::None,i);
            p.next.touch_released=true;
            p.next.touch_pos={i%2?920.f:40.f,266};
            frame(Action::None,i);
        }
        CHECK(p.launched.empty());
        app.shutdown();
    }
    {
        AsyncImageLoader loader;
        CHECK(loader.start());
        for(int i=0;i<10000;i++) loader.request("rapid"+std::to_string(i));
        int received=0;
        DecodedImageResult result;
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(received<3 && std::chrono::steady_clock::now()<until) {
            if (loader.pop_ready(result)) { CHECK(result.ok); received++; }
            else std::this_thread::yield();
        }
        CHECK(received==3 && !loader.pop_ready(result));
        loader.clear_pending();
        loader.stop();
    }
    fs::remove_all(platform.root);
    std::puts("Motion, 18 windows in 3 themes, controller, touch, widgets, SFX and save/restore passed.");
}
