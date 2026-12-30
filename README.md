# Cocoon Vita (Single-Screen Layout)

A clean-room C++20 port of the **Cocoon** single-screen launcher aesthetic and feature set for the **PlayStation Vita (`960×544`)** and **Desktop OpenGL 3.3** preview.

## Core Architecture & Principles

1. **Single Display-Name Configuration:** Set `-DAPP_DISPLAY_NAME="Cocoon"` once in `CMakeLists.txt` — it generates `core/config.hpp`, LiveArea `param.sfo`, window title, and `ux0:data/<DisplayName>/`.
2. **Thin C++20 `IRenderer` (`No vitaGL`):**
   - **Desktop:** OpenGL 3.3 Core (`shaders/glsl/` with continuous SDF rounded shapes, SDF glowing cursor rings, and 2-pass Kawase blur).
   - **PS Vita:** Native `SceGxm` (`src/render/gxm_renderer.cpp`) using `libvita2d` only for display/context/shader-patcher initialization, with **precompiled `.gxp` shaders** embedded in the `.vpk`.
   - **No runtime `libshacccg.suprx` in the VPK:** Compile `shaders/cg/*.cg` → `shaders/gxp/*.gxp` on your dev machine inside Vita3K via `./tools/compile_shaders.sh` (place your own `libshacccg.suprx` in Vita3K's `ur0/data/` — **never commit it**).
   - **Cached Low-Res Blur + `SOLID` Performance Option:** Backdrop blur renders at `240×136` (`1/4` resolution) only when the hero or theme changes. Toggle `GLASS` / `SOLID` anytime in Settings or Quick Settings.
3. **100% Placeholder Art & Audio:** All bundled icons, covers, wallpapers, LiveArea assets, OFL fonts, and synthesized WAV sound effects are generated procedurally by `tools/gen_placeholders.py` (zero ripped proprietary APK assets).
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
- **Start:** Start Menu (Search, Sort Order, Custom Folders, Edit Grid, Home Presets, Log Pod, Picnic Pod, Blur PoC, Settings)
- **Select:** Quick Settings Drawer (System Volume via `sceAVConfig`, `GLASS`/`SOLID`, Theme, Dock Position, RTL Theme Export, 2-step Sleep/Reboot)
- **Front Touchscreen:** Tap tiles/dock/status pill/Game Info Play & tabs; swipe left/right on Home to step pages or items.

## Building

### Desktop Preview (`960×544` OpenGL 3.3 + 17 Unit Test Suites)
```sh
cmake -S . -B build-desktop -DCMAKE_BUILD_TYPE=Release
cmake --build build-desktop -j$(nproc)
ctest --test-dir build-desktop --output-on-failure

# Run interactive preview or Blur Proof-of-Concept:
./build-desktop/cocoon-vita --mock
./build-desktop/cocoon-vita --blur-poc
```

### PS Vita `.vpk` (VitaSDK 2026.08+)
```sh
export VITASDK=/path/to/vitasdk
export PATH="$VITASDK/bin:$PATH"

cmake -S . -B build-vita \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-vita -j$(nproc)
# Output: build-vita/cocoon-vita.vpk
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
