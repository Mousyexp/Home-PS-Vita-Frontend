# Home Vita | Emulator integration and animated banners

Source review, 1 January 2027. No cores installed or benchmarked.

## First playable milestone

Try [gpSP](https://github.com/libretro/gpsp/blob/master/Makefile) first for GBA. Its build produces a static Vita library. Compare against [mGBA 0.11.0](https://github.com/mgba-emu/mgba/releases/tag/0.11.0), published 24 December 2026 with a Vita archive. That download is a standalone app. Evaluate its library separately.

1. Review the pinned core's license and source distribution obligations before linking. Test with homebrew or personal game dumps.
2. Host a single core with Libretro environment, input, video, audio and save callbacks. Enumerate options at runtime. Isolate entry points before adding another static core.
3. Before launch, save the selected tile, stop artwork decoding and scraping, release idle textures and hand over audio. Keep the pause UI available. On exit, flush saves safely, unload the core and restore the same tile.
4. Share Resume, Save, Load, Controls, Video, Audio, Game options and Quit across systems. Hide unsupported features. Let game settings override system defaults. Preserve existing battery saves and keep snapshots separate by core and version.
5. Compare frame pacing, audio, battery drain, peak RAM and CDRAM on the same Vita. Test suspend, low storage and 20 return cycles. Use a separate lightweight runner with the same menus if memory is tight.

## Verified Vita build targets

- GB and GBC · [Gambatte](https://github.com/libretro/gambatte-libretro/blob/master/Makefile.libretro)
- NES · [FCEUmm](https://github.com/libretro/libretro-fceumm/blob/master/Makefile.libretro)
- SNES · [Snes9x 2005](https://github.com/libretro/snes9x2005/blob/master/Makefile)
- Genesis · [PicoDrive](https://github.com/libretro/picodrive/blob/master/Makefile.libretro)
- PS1 · [PCSX ReARMed](https://github.com/libretro/pcsx_rearmed/blob/master/Makefile.libretro)

Keep the following native runners available while testing custom interfaces. A matching pause menu requires cooperation from the running app.

- PSP · [Adrenaline](https://github.com/TheOfficialFloW/Adrenaline/releases/tag/v7)
- N64 · [DaedalusX64](https://github.com/Rinnegatamante/DaedalusX64-vitaGL/releases/tag/Nightly)
- Dreamcast · [Flycast Vita](https://github.com/Rinnegatamante/flycast-vita/releases/tag/v.1.1)
- PICO-8 · [FAKE-08](https://github.com/jtothebell/fake-08/releases/tag/v0.0.2.20)

## DS and 3DS

[DSVita 0.9.4](https://github.com/Grarak/DSVita/releases/tag/0.9.4) is a Rust Vita application. Its [pause interface](https://github.com/Grarak/DSVita/blob/main/src/lib.rs) is a candidate for Home styling. Map screen layout, touch, stick profiles, microphone, lid, states and cheats. Test direct ROM launch separately. Libretro cheat files alone do not provide a core.

[Azahar beta-1](https://github.com/Grarak/azahar/releases/tag/beta-1) ships citra_vita.vpk. Its [Vita build](https://github.com/Grarak/azahar/blob/beta-1/CMakeLists.txt) forces ENABLE_LIBRETRO off. Home's AZAHARPSV launch URI matches the [official bubble](https://github.com/Grarak/azahar/blob/beta-1/src/citra_vita/bubble/main.c). Check paths with spaces, supported formats and return behavior on hardware. Start with a native handoff and a shared UI in the emulator frontend.

## Animated 3DS artwork

Use the owner's already-decrypted game files. The ExeFS banner holds a CBMD container with a compressed CGFX scene, including models, textures and animation. See Azahar's [reader](https://github.com/Grarak/azahar/blob/beta-1/src/citra_vita/banner_cgfx.h) and [player](https://github.com/Grarak/azahar/blob/beta-1/src/citra_vita/banner_player.h).

- Validate lengths and cap decompression. Review GPL obligations before adapting Azahar code. Keep the emulated GPU out of idle Home.
- Prototype rendering one title in a separate helper. Cache a silent animated preview by title, file size, modification time and renderer version. Evaluate real-time rendering against that baseline.
- Center the 400 x 240 composition in the selection header and pre-play view. Wait for scrolling to settle, cancel stale work and stream only the selected preview. Two RGBA surfaces require 750 KiB before alignment and decoder overhead. Release them before launching.
- Check orientation, animation, transparency, language and memory after repeated selection. Fall back to existing artwork if unavailable. Keep extracted game assets local.
