# Home Vita | Memory and emulator roadmap

## What needs to stay in memory?

For ordinary return after a game closes, Home already exits after a successful handoff. Vita Auto Launcher can reopen it. The launcher does not need to occupy RAM throughout play. A paused system app has a different memory budget and lifecycle. Keep the normal app as the baseline until physical measurements justify that change.

## 0.6.5 memory changes

- Six font pages retain the same glyph dimensions, antialiasing and filtering. Four 512 x 512 pages and two 1024 x 512 pages use 2 MiB of single-channel coverage instead of 8 MiB RGBA on the native path. The largest temporary pixel buffer drops from 2 MiB to 512 KiB. RGBA remains a fallback.
- Load only the active variant of eight 160 x 160 system tiles. This avoids 800 KiB in steady state. Deferred texture destruction temporarily overlaps variants during a theme switch.
- Above 12 MiB of cached artwork, start retiring unused images after 120 frames, one per 15 frames. Otherwise keep them for 480 frames. The 24 MiB upper budget remains available for visible art.
- The combined 6.78 MiB figure describes texture payloads. Heap usage, RAM and CDRAM allocation overhead, cache occupancy and total process memory need hardware measurements. Keep the existing heap setting until peak usage is known.

## First hardware pass

Compare 0.6.4 and 0.6.5 on the same Vita with the same library. Record free user memory, CDRAM, peak heap occupancy, texture bytes and frame times at boot, after 30 seconds idle, after scrolling a large folder, in artwork sync, after repeated theme swaps and after returning from a game. Check small labels, light and dark text, bold headings and clipping. Verify no persistent allocation growth across ten open/close cycles.

## Later integration sequence

1. Test the existing Vita Auto Launcher handoff with COCOON001. Verify return to the same selection, playtime counted once, failed launches, boot recovery and disabled-plugin behavior. Home already detects plugin conflicts, writes launched and consumes played.txt. Audit the existing second launch request before adding more launch logic. Keep only one return plugin active. Defer the optional cover and any system-app conversion.
2. Build one shared game settings and pause interface. Offer only controls the active emulator supports. Resolve global, system and game overrides in that order. Keep saves per game, version save states by core, and flush saves before returning Home. External runners can share pre-launch settings but require cooperation to show a matching in-game menu.
3. Prototype one GBA core using a source and license review first. Suspend scraping and release unused textures, decoder queues and UI audio before starting one core. Reuse the display and input layer. Measure audio underruns, frame pacing, save recovery and peak RAM. If memory is tight, use a small separate runner with the same UI and automatic return. Follow with GB/GBC, NES and SNES. Benchmark PS1, N64 and Dreamcast independently.
4. Evaluate Grarak's native Azahar beta-1 and DSVita for 3DS and DS. Keep PSP on Adrenaline. See [the emulator plan](emulator-integration.md) for verified targets and animated banners.
5. Consider writing a new plugin only if a measured gap remains. No plugin, firmware, configuration or emulator changes were made in this build.

## Sources checked January 1, 2027

- https://github.com/Fanatiikon/vita-auto-launcher#for-launcher-developers
- Home source in src/platform/vita_platform.cpp, src/platform/return_plugins.cpp, src/data/rom_scanner.cpp and src/render/
- Installed VitaSDK GXM formats and vita2d single-channel atlas implementation. Emulator milestones are design recommendations, not compatibility test results.
