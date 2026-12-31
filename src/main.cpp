#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/config.hpp"
#include "ui/launcher_app.hpp"

#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include "platform/vita_platform.hpp"
#include "render/gxm_renderer.hpp"

extern "C" {
unsigned int _newlib_heap_size_user = 128 * 1024 * 1024;
}
#else
#include "platform/desktop_platform.hpp"
#include "render/gl3_renderer.hpp"
#endif

int main(int argc, char** argv) {
    using namespace cocoon;

    StartupOptions opts{};
#ifndef __vita__
    std::string asset_root = "assets";
    std::string data_root = "vita-data";
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--blur-poc") == 0) {
            opts.start_in_blur_poc = true;
        } else if (std::strcmp(argv[i], "--mock") == 0) {
            opts.force_mock_mode = true;
        } else if (std::strcmp(argv[i], "--rows") == 0 && i + 1 < argc) {
            opts.force_grid_rows = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--one-row") == 0 && i + 1 < argc) {
            opts.force_one_row_style = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--overlay") == 0 && i + 1 < argc) {
            opts.force_overlay = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--info-tab") == 0 && i + 1 < argc) {
            opts.force_info_tab = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--surface") == 0 && i + 1 < argc) {
            opts.force_surface = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            opts.force_theme = std::stoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--splash") == 0) {
            opts.force_splash_screen = true;
        } else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            opts.screenshot_path = argv[++i];
            opts.screenshot_after_frames = 6;
        } else if (std::strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            asset_root = argv[++i];
        } else if (std::strcmp(argv[i], "--data") == 0 && i + 1 < argc) {
            data_root = argv[++i];
        }
    }

    DesktopPlatform platform(asset_root, data_root);
    if (!platform.init()) return 1;
    Gl3Renderer renderer(platform.window());
    if (!renderer.init(platform.asset_root())) return 1;
#else
    (void)argc;
    (void)argv;
    VitaPlatform platform;
    if (!platform.init()) {
        sceKernelExitProcess(1);
        return 1;
    }
    GxmRenderer renderer;
    if (!renderer.init(platform.asset_root())) {
        platform.shutdown();
        sceKernelExitProcess(1);
        return 1;
    }
#endif

    LauncherApp app(platform, renderer);
    if (!app.init(opts)) {
        renderer.shutdown();
        platform.shutdown();
#ifdef __vita__
        sceKernelExitProcess(1);
#endif
        return 1;
    }

    auto prev = std::chrono::steady_clock::now();
    bool running = true;
    while (running) {
        auto now = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(now - prev).count();
        prev = now;
        if (dt < 0.001f) dt = 0.001f;
        if (dt > 0.05f) dt = 0.05f;
        running = app.tick_and_render(dt);
    }

    app.shutdown();
    renderer.shutdown();
    platform.shutdown();

#ifdef __vita__
    sceKernelExitProcess(0);
#endif
    return 0;
}
