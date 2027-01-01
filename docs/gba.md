# Home 0.6.6 experimental GBA player

Install Home-Vita-0.6.6.vpk with VitaShell as an update to COCOON001. Back up ux0:data/Home before testing.
Select an extracted .gba file in Home. Press Triangle, choose Change Player, then Home gpSP. Launch normally. The existing external players remain available.

Use D-pad, Cross for A, Circle for B, Start, Select and shoulders. Triangle pauses and writes battery RAM. In the pause menu use Cross to select, Circle to resume. Save and return to Home writes battery RAM again. Save state uses a single manual slot. Display switches between 3x and fit.

Home uses ux0:data/Home/gba-<path hash>.sav, .state and .fit with .bak backups. Keep ROM paths stable. External players use separate saves. Exit through the menu before closing Home. Forced closure can lose progress since the last pause. Use trusted games and local states only.

The bundled original probe.gba displays a single red pixel at top left that turns blue while A is down. It has no soundtrack. Hardware speed, audio, suspend and game compatibility are unverified.

## Rebuild with VitaSDK and the project's usual dependencies

The corresponding source includes libretro/gpsp at e887ade1761fbd7622ad0f41e7966741b8e7e8ba (https://github.com/libretro/gpsp) under build-tests/gpsp. See its COPYING and bios/README.md for the GPL and open BIOS credits. No Nintendo BIOS required.

    make -C build-tests/gpsp -j4 platform=vita HAVE_DYNAREC=0 CODE_DEFINES=-DROM_BUFFER_SIZE=8
    cmake -G Ninja -S . -B build-vita -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" -DVITA=ON -DAPP_VERSION=00.66
    ninja -C build-vita

Without that archive at configure time the built-in player is omitted. For the host test use a separate gpSP checkout at build-tests/gpsp-host.

    make -C build-tests/gpsp-host -j4 platform=unix HAVE_DYNAREC=0 STATIC_LINKING=1 TARGET=libgpsp.a OVERCLOCK_60FPS=1 CODE_DEFINES=-DROM_BUFFER_SIZE=8
    cd build-tests
    arm-vita-eabi-as -mcpu=arm7tdmi ../tests/gba_probe.s -o probe.o
    arm-vita-eabi-ld -Ttext 0x08000000 probe.o -o probe.elf
    arm-vita-eabi-objcopy -O binary probe.elf probe.gba
    g++ -std=c++20 -I../src -Igpsp-host/libretro/libretro-common/include ../tests/gba_smoke.cpp gpsp-host/libgpsp.a -o smoke
    ./smoke
