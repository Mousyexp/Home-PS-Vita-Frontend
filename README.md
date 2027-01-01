# Cocoon Vita (Single-Screen Layout)

A C++20 homebrew launcher for the PlayStation Vita (960 x 544), combining Cocoon and iiSU interface artwork with native controls. A desktop OpenGL build and a mock library are available for testing.

## Home and widgets in 0.5.1

- The iiSU dock opens **Home**, **Apps**, **Games**, **Trophies**, **Friends** and **Search**. Apps includes homebrew. Games omits homebrew. Trophies opens per-title details. Friends hands off to the Vita Friends application outside mock mode. Choose **Start > Settings > Dock Shortcuts** to restore the Cocoon Pods dock.
- Open **Home** or **Start > Settings > Home Widgets**. Choose a widget with the D-pad or tap it. L and R move it, Triangle toggles its visibility on the banner, and Confirm opens it. The first two enabled widgets appear on the root banner. Docket, the hidden banner, edit mode and folders leave the grid unobstructed. The launcher saves the order and visibility in state.ini.
- **Continue** opens the most recent game or the Games shelf if the history is empty. **Favorites** filters the library. **Playtime** opens Log with per-game activity. **Library** opens All Apps. **System** opens Quick Settings. **Gallery** opens Picnic. Confirm or tap a picture to toggle fullscreen.
- In the Apps and Games shelves, Square opens details. In Search, tap the keyboard, clear button, platform filters or result cards. The first tap selects a different card, tapping the selected card launches it. Controller shortcuts still work. Media shows the available screenshot, banner and logo with an empty state for missing images.
- The 18 launcher overlays share native layouts with iiSU images, cards, buttons or backdrops. The Vita keyboard and system applications keep their own UI. Light, dark and OLED themes use the corresponding light or dark artwork. The renderer uses time-based easing, damped motion and continuous rounded geometry.

### Artwork and sound

This build includes interface resources from Cocoon and [iiSU Alpha 7.5](https://github.com/iisu-network/iiSU/releases/tag/0.0.7.5). The iiSU resource names and conversions are in [tools/extract_iisu_assets.py](tools/extract_iisu_assets.py). Search uses the iiSU vector inside a launcher-specific badge. Physical Vita button labels are preserved. The new sounds cover opening and closing Home, the context menu, Friends, and launching apps, Vita games and ROMs. Use **Select > UI Sound SFX** to mute the interface.

All converted assets are included. Building from source needs no Android package. To regenerate the resources from an authorized unpacked copy, use Python 3.10+, Pillow, FFmpeg and rsvg-convert. Original artwork and sounds belong to their respective creators.

~~~sh
python3 tools/extract_iisu_assets.py /path/to/unpacked-iiSU-Alpha-7.5
~~~

## Core Architecture & Principles

1. **Single Display-Name Configuration:** Set `-DAPP_DISPLAY_NAME="Cocoon"` once in `CMakeLists.txt` — it generates `core/config.hpp`, LiveArea `param.sfo`, window title, and `ux0:data/<DisplayName>/`.
2. **Thin C++20 `IRenderer` (`No vitaGL`):**
   - **Desktop:** OpenGL 3.3 Core (`shaders/glsl/` with continuous SDF rounded shapes, SDF glowing cursor rings, and 2-pass Kawase blur).
   - **PS Vita:** Native `SceGxm` (`src/render/gxm_renderer.cpp`) using `libvita2d` only for display/context/shader-patcher initialization, with optional precompiled .gxp shaders. The default build uses the SOLID material fallback when they are absent.
   - **No runtime `libshacccg.suprx` in the VPK:** Compile `shaders/cg/*.cg` → `shaders/gxp/*.gxp` on your dev machine inside Vita3K via `./tools/compile_shaders.sh` (place your own `libshacccg.suprx` in Vita3K's `ur0/data/` — **never commit it**).
   - **Cached Low-Res Blur + `SOLID` Performance Option:** Backdrop blur renders at `240×136` (`1/4` resolution) only when the hero or theme changes. Toggle `GLASS` / `SOLID` anytime in Settings or Quick Settings.
3. **Assets** include the converted launcher graphics and UI sounds, bundled fonts, and sample art for mock games.
4. **Vita3K Daily Testing + Mock Mode:**
   - Vita3K is an officially supported daily target (pinned in `tools/vita3k_pin.env`). Test both **Vulkan** and **OpenGL** renderers.
   - **Never treat Vita3K timings/FPS as real PS Vita performance.**
   - Built-in **Mock Mode** supplies a multi-platform demo library and simulated launch/return flow (saving and restoring `state.ini`).
5. **Auto-Return Plugins (No Custom Plugin):**
   - Supports either [`Fanatiikon/vita-auto-launcher`](https://github.com/Fanatiikon/vita-auto-launcher) **OR** [`jimbob4000/Vita-Return-to-Launcher`](https://github.com/jimbob4000/Vita-Return-to-Launcher) — **never both at once** (running two return plugins can freeze LiveArea). Cocoon checks `ux0:tai/config.txt` / `ur0:tai/config.txt` at startup and displays a conflict banner if both are active.

## Supported Vita Emulators & Launch Backends

| System | Emulator / Backend | Vita TitleID | Launch Method | Default ROM Paths (Auto-Scanned) |
| :--- | :--- | :--- | :--- | :--- |
| **PS Vita / Homebrew** | Native LiveArea | `<TitleID>` | `psgm:play?titleid=<TID>` | `ux0:app/*/sce_sys/param.sfo` |
| **PSP / PS1 (ePSP)** | Adrenaline Bubble Booter / Adrenaline | `RETROLNCR` / `PSPEMUCFW` | 320-byte `boot.bin` (`BBD1`, v7/v8) or `target_path.txt` fallback | `<part>:pspemu/ISO/`, `PSP/GAME/` (`ux0:`/`uma0:`/`ur0:`/`imc0:`/`xmc0:`) |
| **PS1 / GBA / GBC / SNES / NES / MD** | RetroArch | `RETROVITA` | `psgm:play?titleid=RETROVITA&param=<core>&param2=<rom>` | `ux0:data/RetroFlow/ROMS/`, `ux0:roms/`, `ux0:data/retroarch/playlists/*.lpl` |
| **SNES / GBA / NES / MD / PS1** | Emu4Vita++ | `EMU4VPLUS` | `psgm:play?titleid=EMU4VPLUS&core=<core>&rom=<uri>` | Per-game **Player Picker** (`Triangle` → `Change Player`) |
| **Nintendo 64** | DaedalusX64 | `DEDALOX64` | `psgm:play?titleid=DEDALOX64&param=<rom>` | `ux0:data/RetroFlow/ROMS/Nintendo - Nintendo 64/`, `ux0:data/DaedalusX64/Roms/` |
| **Sega Dreamcast** | Flycast | `FLYCASTDC` | `psgm:play?titleid=FLYCASTDC&param=<rom>` | `ux0:data/RetroFlow/ROMS/Sega - Dreamcast/`, `ux0:roms/dc/` |
| **Nintendo DS** | DSVita | `DSVITA000` | `psgm:play?titleid=DSVITA000&param=<rom>` | `ux0:data/RetroFlow/ROMS/Nintendo - Nintendo DS/`, `ux0:data/dsvita/` |
| **Nintendo 3DS** | Azahar | `AZAHARPSV` | `psgm:play?titleid=AZAHARPSV&param=<rom>` | `ux0:data/RetroFlow/ROMS/Nintendo - Nintendo 3DS/`, `ux0:data/azahar/roms/` |
| **PICO-8** | FAKE-08 | `FAKE00008` | `psgm:play?titleid=FAKE00008&param=<rom>` | `ux0:data/RetroFlow/ROMS/Lexaloffle Games - Pico-8/`, `ux0:data/fake08/` |

### RetroFlow Compatibility
Cocoon automatically scans **RetroFlow Launcher** ROM folders (`ux0:data/RetroFlow/ROMS/`), covers (`COVERS/`), and backgrounds (`BACKGROUNDS/`), cleans No-Intro/Redump filenames (`(USA) [!]`), deduplicates `.bin`/`.cue` disc sheets, skips save/BIOS/hidden files (preserving `bioship*` and `.p8.png`), and persists custom per-system overrides to `rom_dirs.ini`.

## Controls & Touch
- **D-Pad / Left Stick:** Navigate grid, 1-row layouts (Standard / Carousel / Cover Flow / Docket), or Dock
- **Cross (or Circle on JP/Asian Vita):** Open Folder / Game Info / Launch
- **Circle (or Cross):** Back / Exit Folder / Close Overlay
- **Square:** Single-Screen Game Info (Hero + 4-Tab Drawer: Info, Media, Vita Trophies, Activity Log)
- **Triangle:** Item Context Menu (Launch, Game Info, Per-Game Player Picker, Favorite, Custom Folder, Move Tile)
- **L / R Triggers:** Grid Zoom (`1–5` rows) or Tab/Platform Switching inside modals
- **Start:** Start Menu (Search, Artwork, Silk, Sort, Custom Folders, Edit Grid, Presets, Log, Picnic, Settings and Rescan)
- **Select:** Quick Settings Drawer (System Volume via `sceAVConfig`, `GLASS`/`SOLID`, Theme, Dock Position, RTL Theme Export, 2-step Sleep/Reboot)
- **Front Touchscreen:** Tap tiles/dock/status pill/Game Info Play & tabs; swipe left/right on Home to step pages or items.

## Building

### Desktop Preview (`960×544` OpenGL 3.3 + 22 core test suites and launcher tests)
```sh
cmake -S . -B build-desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build-desktop -j$(nproc)
ctest --test-dir build-desktop --output-on-failure

# Run interactive preview or Blur Proof-of-Concept:
./build-desktop/cocoon-vita --mock
./build-desktop/cocoon-vita --blur-poc
```

The home_tests target uses mock input, audio and a recording renderer. It checks all overlays in the three themes, spring motion at 30, 60 and 120 Hz, rounded-strip geometry, widget state, touch and launch-failure recovery. These checks do not measure console performance. For a live check, try rapid direction changes, opening a game from a filtered shelf and returning, toggling widgets, and a cold restart to confirm persistence.

### PS Vita `.vpk` (VitaSDK 2026.08+)
```sh
export VITASDK=/path/to/vitasdk
export PATH="$VITASDK/bin:$PATH"

cmake -S . -B build-vita \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-vita -j$(nproc)
# Outputs in build-vita/ include cocoon-vita.vpk and eboot.bin
```

### Compiling Cg Shaders to `.gxp` inside Vita3K (Dev Machine Only)
```sh
# Requires Vita3K with your own libshacccg.suprx in Vita3K's ur0/data/ (never commit it)
VITA3K_BIN=/path/to/Vita3K VITA3K_FS=/path/to/Vita3K/fs/ux0 ./tools/compile_shaders.sh
```

### Running in Vita3K (Vulkan & OpenGL)
```sh
./tools/run_vita3k.sh --backend vulkan --mock
./tools/run_vita3k.sh --backend opengl --mock
```

## Real-Vita Hardware Checkpoints
See [docs/HARDWARE_CHECKPOINTS.md](docs/HARDWARE_CHECKPOINTS.md) for the step-by-step verification checklist across:
1. **Checkpoint 1 — Launch Prototype:** Vita (`psgm:play`), PSP/PS1 (Adrenaline / `RETROLNCR`), RetroArch, DSVita, Azahar 3DS, and atomic `state.ini` save/restore.
2. **Checkpoint 2 — End of Milestone 3:** Precompiled `.gxp` GXM blur vs `SOLID` performance, real `ux0:app` + `pspemu` + RetroFlow scanning, and single auto-return plugin behavior.
3. **Checkpoint 3 — Public Release:** Full regression pass on PS Vita 1000/2000 & PSTV.
