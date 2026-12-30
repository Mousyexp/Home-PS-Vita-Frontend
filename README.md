# Cocoon Vita (Single-Screen Layout)

A clean-room C++20 port of the **Cocoon** single-screen launcher layout for the **PlayStation Vita (`960×544`)** and **Desktop OpenGL 3.3** preview.

## Core Design Principles

1. **Single Display-Name Configuration:** Set `-DAPP_DISPLAY_NAME="Cocoon"` once in `CMakeLists.txt` — it generates `core/config.hpp`, LiveArea `param.sfo`, window title, and `ux0:data/<DisplayName>/`.
2. **Thin C++20 `IRenderer` (`No vitaGL`):**
   - **Desktop:** OpenGL 3.3 Core (`shaders/glsl/`)
   - **PS Vita:** Native `SceGxm` (`src/render/gxm_renderer.cpp`) using `libvita2d` only for display/context/shader-patcher initialization, with **precompiled `.gxp` shaders** embedded in the `.vpk`.
   - **No runtime `libshacccg.suprx` in the VPK:** Compile `shaders/cg/*.cg` → `shaders/gxp/*.gxp` on your dev machine inside Vita3K via `./tools/compile_shaders.sh` (place your own `libshacccg.suprx` in Vita3K's `ur0/data/` — **never commit it**).
   - **Cached Low-Res Blur + `SOLID` Performance Option:** Backdrop blur renders at `240×136` (`1/4` resolution) only when the hero or theme changes. Switch to `SOLID` anytime (press `Select` on Home or in Settings).
3. **Placeholder Assets Only:** All bundled art, LiveArea bubble files, icons, OFL fonts, and synthesized WAV sound effects are generated procedurally by `tools/gen_placeholders.py` — zero ripped proprietary files.
4. **Vita3K Daily Testing + Mock Mode:**
   - Vita3K is an officially supported daily test target (pinned in `tools/vita3k_pin.env`). Test both **Vulkan** and **OpenGL** renderers.
   - **Never treat Vita3K timings/FPS as real PS Vita performance.**
   - Built-in **Mock Mode** supplies a fake multi-platform library and simulated launch/return flow (saving and restoring `state.ini`) when running on Desktop or in Vita3K without installed games.
5. **Auto-Return Plugins (No Custom Plugin):**
   - Supports either [`Fanatiikon/vita-auto-launcher`](https://github.com/Fanatiikon/vita-auto-launcher) **OR** [`jimbob4000/Vita-Return-to-Launcher`](https://github.com/jimbob4000/Vita-Return-to-Launcher) — **never install both at once** (running two return plugins can freeze LiveArea). Cocoon detects `tai/config.txt` at startup and displays a conflict banner if both are present.

## Building

### Desktop Preview (`960×544` OpenGL 3.3 + Unit Tests)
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
1. **Checkpoint 1 — Launch Prototype:** Verify Vita (`psgm:play`), PSP/PS1 (Adrenaline), RetroArch (`RETROVITA`), and state save/restore on hardware.
2. **Checkpoint 2 — End of Milestone 3:** Verify GXM `.gxp` blur performance vs. `SOLID`, real `ux0:app` + `pspemu` + RetroArch scanning, and single return-plugin behavior.
3. **Checkpoint 3 — Each Public Release:** Full hardware pass on PS Vita 1000/2000 & PSTV.
