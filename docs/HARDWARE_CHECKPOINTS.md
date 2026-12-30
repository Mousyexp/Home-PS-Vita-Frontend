# Real PS Vita Hardware Checkpoints

Vita3K is the daily test target (testing both Vulkan and OpenGL renderers), but **never treat Vita3K timings or launch quirks as real PS Vita hardware results**. Use this checklist at each of the three real-Vita checkpoints.

---

## Checkpoint 1 — Launch Prototype & State Restore

**Build artifact:** `build-vita/cocoon-vita.vpk` (installed via VitaShell).

1. **Boot & Diagnostics Check:**
   - Launch `Cocoon` from LiveArea.
   - Open **Settings → Hardware & Launch Diagnostics (Checkpoint 1)**.
   - Press **Confirm** to run the live Self-Check: verify `state.ini=OK`, `Adrenaline boot.bin(320B/BBD1)=OK`, and confirm your installed emulators (`PSPEMUCFW`, `RETROLNCR`, `RETROVITA`, `EMU4VPLUS`, `DEDALOX64`, `FLYCASTDC`, `DSVITA000`, `AZAHARPSV`, `FAKE00008`) show `READY`.
   - Confirm **Auto-Return Plugin** reports **at most one** plugin (`VitaAutoLauncher` OR `Return-to-Launcher`, never `CONFLICT`).
2. **Native PS Vita Launch (`psgm:play`):**
   - Turn **Mock Mode OFF** in Settings.
   - Select an installed Vita game or homebrew (e.g. VitaShell), launch it, and verify `sceAppMgrLaunchAppByUri` boots cleanly without error `0x80802026`.
   - Exit back to Cocoon and verify the toast `"Restored position after: <Title>"` appears with the cursor back on the exact same tile/folder.
3. **PSP & PS1 Launch (Adrenaline):**
   - Verify PSP `.iso`/`.cso` (`ux0:pspemu/ISO/`) and PS1 `EBOOT.PBP` (`ux0:pspemu/PSP/GAME/`) appear with extracted icons/backgrounds.
   - Launch a PSP ISO and a PS1 PBP:
     - If `RETROLNCR` (Adrenaline Bubble Booter) is installed, verify `ux0:app/RETROLNCR/data/boot.bin` (320 bytes with `BBD1` marker) boots directly into the game.
     - Otherwise verify fallback writes `ux0:pspemu/PSP/GAME/BOOT/target_path.txt` and launches `PSPEMUCFW`.
4. **RetroArch / Emu4Vita++ / Standalone Emulators:**
   - Launch at least one RetroArch title (`RETROVITA`), test **Triangle → Change Player** to switch a SNES/GBA/PS1 title to **Emu4Vita++** (`EMU4VPLUS`), and test any installed standalone emulators (**DSVita** `DSVITA000`, **Azahar 3DS** `AZAHARPSV`, **DaedalusX64** `DEDALOX64`, **Flycast** `FLYCASTDC`, **FAKE-08** `FAKE00008`).
5. **Hardware Inputs & Audio:**
   - Verify rapid D-pad scrolling has zero audio stutter (background `sceKernelCreateThread` SFX worker).
   - Verify front touchscreen tap (tiles, dock, Game Info Play/Back/Tabs) and horizontal swipe gestures.
   - Verify Quick Settings (`Select`) adjusts real system volume (`sceAVConfig`), and Wi-Fi / Battery / Clock telemetry update live.
   - Verify **Search Library → Square** opens native Vita `SceImeDialog` OSK cleanly.

---

## Checkpoint 2 — End of Milestone 3 (`.gxp` Blur & Full Library)

1. **Precompiled `.gxp` Shaders (Zero Runtime `libshacccg.suprx`):**
   - On the dev machine, compile `shaders/cg/{blur,glass}_{v,f}.cg` inside Vita3K with `./tools/compile_shaders.sh` and rebuild `build-vita/cocoon-vita.vpk` with `shaders/gxp/*.gxp` bundled.
   - Verify on a stock HENkaku/h-encore Vita **without** `libshacccg.suprx` installed that `GLASS` mode renders smooth cached `240×136` blur with zero crash, and compare battery/frame pacing against `SOLID` performance mode.
2. **RetroFlow Directory & Art Auto-Import:**
   - Verify `ux0:data/RetroFlow/{ROMS,COVERS,BACKGROUNDS}/` and custom `rom_dirs.ini` overrides populate cleanly with No-Intro title cleaning and `.bin`/`.cue` deduplication.
3. **Single Auto-Return Plugin Verification:**
   - With **only** `VitaAutoLauncher`: verify returning from a launched game brings back Cocoon and ingests `ux0:data/VitaAutoLauncher/played.txt` into Log Pod playtime.
   - Or with **only** `Vita-Return-to-Launcher`: verify `Quick Settings → Export RTL PS Menu Theme` writes `ux0:data/ReturnToLauncher/themes/COCOON001/theme.ini`.
4. **Trophies & Screenshots:**
   - Open **Game Info → Achievements** on a real Vita game to verify `ur0:user/00/trophy/db/trophy_local.db` SQLite reading.
   - Open **Picnic Pod** to verify real `ux0:picture/SCREENSHOT/` captures load.

---

## Checkpoint 3 — Each Public Release

- Full pass on **PS Vita 1000 (OLED)**, **PS Vita 2000 (LCD)**, and **PSTV** (confirming Light, Dark, and OLED themes, `O`/`X` region swap from `SceAppUtil`, Sleep/Reboot 2-step confirmation, and clean install/upgrade preserving `ux0:data/Cocoon/*.ini`).
- Verify `.vpk` contents contain **no** `*.suprx`, `*.skprx`, `*.apk`, or proprietary ripped assets (`unzip -l build-vita/cocoon-vita.vpk`).
