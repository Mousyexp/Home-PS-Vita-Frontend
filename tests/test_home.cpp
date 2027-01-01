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
bool load_png_rgba(const std::string&, ImageRGBA&) { return false; }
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
    TextureId create_texture_rgba(int,int,const uint8_t*) override { return 0; }
    TextureId load_texture_png(const std::string& path) override {
        if (!fs::is_regular_file(path)) return 0;
        paths.push_back(path);
        return static_cast<TextureId>(paths.size()-1);
    }
    void destroy_texture(TextureId) override {}
    bool supports_gpu_blur() const override { return false; }
    bool begin_blur_capture() override { return false; }
    void end_blur_capture_and_blur(float) override {}
    void draw_rect(Rect,Color,float) override {}
    void draw_gradient_rect(Rect,Color,Color,float) override {}
    void draw_rect_outline(Rect,Color,float,float) override {}
    void draw_textured_rect(Rect,TextureId id,Color,float) override { art.insert(paths.at(id)); }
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
        {W::GameInfo,"detail_dark"}, {W::StartMenu,"flat_apps"}, {W::ItemMenu,"card_"},
        {W::Settings,"platforms_"}, {W::AppDrawer,"apps_hero_"}, {W::BlurPoc,"detail_"},
        {W::MockRunningGame,"card_"}, {W::Presets,"layout_"}, {W::LogPod,"detail_"},
        {W::PicnicPod,"detail_"}, {W::QuickSettings,"card_"}, {W::Search,"keyboard"},
        {W::PlayerPicker,"controller"}, {W::ScanSettings,"platforms_"}, {W::Diagnostics,"source_"},
        {W::SilkPod,"theme_"}, {W::Scrape,"source_"}, {W::Widgets,"home_hero_"}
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
            CHECK(display.art.count(path + ".png"));
        }
    }
}

int main() {
    verify_strips();
    verify_motion();
    TestPlatform platform;
    Display display;
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    platform.root = (fs::temp_directory_path() / ("cocoon-home-" + std::to_string(id))).string();
    CHECK(fs::create_directory(platform.root));
    CHECK(dock_hit(dock_rect(true), {325,36}) == 0);
    CHECK(dock_hit(dock_rect(false), {666,508}) == 5);
    CHECK(dock_hit(dock_rect(false), {290,508}) == -1);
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
        for (const auto& slot : kIisuDock) {
            CHECK(display.art.count(std::string("assets/ui/")+slot.texture+".png"));
            CHECK(fs::exists(std::string("assets/ui/")+slot.selected+".png"));
        }
        CHECK(display.labels.count("Continue") && display.labels.count("Favorites"));
        tap(325,508);
        CHECK(display.labels.count("Home widgets") && platform.sound=="iisu_open");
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
        CHECK(display.labels.count("Playtime") && !display.labels.count("Continue"));
        CHECK(display.art.count("assets/ui/iisu_home_sel.png"));
        tap(635,110);
        CHECK(display.labels.count("Favorites") && platform.sound=="iisu_open_apps");
        step(Action::Cancel);
        CHECK(platform.sound=="iisu_exit_apps");
        tap(387,508);
        CHECK(display.labels.count("All Apps"));
        step(Action::Right);
        CHECK(platform.sound=="iisu_menu_nav");
        step(Action::Info);
        CHECK(display.labels.count("Game Info"));
        step(Action::Cancel); step(Action::Cancel);
        CHECK(display.labels.count("All Apps"));
        step(Action::Cancel);
        tap(449,508);
        CHECK(display.labels.count("Games"));
        step(Action::Confirm);
        CHECK(!platform.launched.empty() && platform.sound=="iisu_game");
        step(Action::Cancel);
        CHECK(load_settings_and_state(platform.root,config,state));
        const auto previous_id = state.last_launched_id;
        platform.fail_launch = true;
        tap(449,508); step(Action::Right); step(Action::Confirm);
        CHECK(display.labels.count("Test launch rejected"));
        CHECK(load_settings_and_state(platform.root,config,state));
        CHECK(state.last_launched_id == previous_id);
        platform.fail_launch = false;
        step(Action::Cancel);
        tap(511,508);
        CHECK(display.labels.count("Trophies"));
        step(Action::Confirm);
        CHECK(display.labels.count("Achievements"));
        step(Action::Cancel); step(Action::Cancel); step(Action::Cancel);
        tap(573,508);
        CHECK(platform.sound=="iisu_friends");
        tap(635,508);
        CHECK(platform.sound=="iisu_open_apps");
        for (int i=0;i<16;++i) step();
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
        CHECK(display.labels.count("Game Info") && display.labels.count(platform.launched));
        step(Action::Cancel); step(Action::Cancel);
        tap(705,192);
        CHECK(display.labels.count("Log"));
        step(Action::Down);
        CHECK(platform.sound=="log_cursor");
        step(Action::Confirm);
        CHECK(display.labels.count("Activity Log"));
        step(Action::Cancel); step(Action::Cancel); step(Action::Cancel);
        tap(325,508);
        tap(750,370);
        CHECK(display.labels.count("Picnic"));
        step(Action::Confirm);
        CHECK(platform.sound=="picnic_select");
        step(Action::Cancel); step(Action::Cancel);
        tap(325,508); tap(420,370);
        CHECK(platform.sound=="status_open");
        step(Action::Cancel);
        tap(325,508); tap(120,370);
        CHECK(display.labels.count("All Apps"));
        step(Action::Cancel);
        step(Action::Start); step(Action::Up); step(Action::Up); step(Action::Confirm);
        step(Action::Up); step(Action::Up); step(Action::Right);
        CHECK(display.labels.count("Cocoon Pods"));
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
        CHECK(display.labels.count("Playtime") && !display.labels.count("Continue"));
        platform.next.touch_pressed = true;
        platform.next.touch_pos = {325,36};
        CHECK(app.tick_and_render(1.f/60));
        platform.next.touch_released = true;
        platform.next.touch_pos = {325,36};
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
    fs::remove_all(platform.root);
    std::puts("Motion, 18 windows in 3 themes, controller, touch, widgets, SFX and save/restore passed.");
}
