#!/usr/bin/env bash
# End-to-end verification: Desktop build + core and launcher tests + PS Vita VPK + shaderc VPK + VPK hygiene audit.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export VITASDK="${VITASDK:-/home/antigravity/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

echo "=== [1/4] Building Desktop OpenGL 3.3 target + running all unit tests ==="
cmake -S "$ROOT" -B "$ROOT/build-desktop" -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build-desktop" -j"$(nproc)"
ctest --test-dir "$ROOT/build-desktop" --output-on-failure -V

echo "=== [2/4] Building PS Vita VPK (VitaSDK native SceGxm) ==="
cmake -S "$ROOT" -B "$ROOT/build-vita" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build-vita" -j"$(nproc)"

echo "=== [3/4] Building Vita3K Cg->GXP Shader Compiler VPK (CCNSDR001) ==="
python3 "$ROOT/tools/shaderc/embed_cg.py" "$ROOT/shaders/cg" "$ROOT/build-shaderc/cg_sources.hpp"
cmake -S "$ROOT/tools/shaderc" -B "$ROOT/build-shaderc" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$ROOT/build-shaderc" -j"$(nproc)"

echo "=== [4/4] Auditing VPK contents (zero .suprx/.skprx/.apk + PNG8 LiveArea) ==="
python3 - "$ROOT" <<'PY'
import io
import sys
import wave
import zipfile
from pathlib import Path
from PIL import Image

root = Path(sys.argv[1])
expected = [
    ("sce_sys/icon0.png", (128, 128)),
    ("sce_sys/livearea/contents/bg.png", (840, 500)),
    ("sce_sys/livearea/contents/frame1.png", (840, 414)),
]
with zipfile.ZipFile(root / "build-vita/cocoon-vita.vpk") as package:
    names = package.namelist()
    if package.testzip() or len(set(names)) != len(names):
        raise SystemExit("VPK contains damaged files or duplicate entries")
    if any(n.lower().endswith((".suprx", ".skprx", ".apk")) for n in names):
        raise SystemExit("Android package or plugin found in VPK")
    if package.read("eboot.bin") != (root / "build-vita/eboot.bin").read_bytes():
        raise SystemExit("VPK does not contain the new executable")
    for rel, size in expected:
        with Image.open(io.BytesIO(package.read(rel))) as image:
            mode = "RGBA" if rel.endswith("frame1.png") else "P"
            if image.size != size or image.mode != mode:
                raise SystemExit(f"{rel} must be {size} (mode {mode})")
            image.verify()
    for path in (root / "assets").rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(root).as_posix()
        data = package.read(rel)
        if data != path.read_bytes():
            raise SystemExit(f"Outdated VPK asset {rel}")
        if rel.startswith("assets/ui/iisu_") and path.suffix == ".png":
            with Image.open(io.BytesIO(data)) as image:
                image.verify()
        if path.suffix == ".wav":
            with wave.open(io.BytesIO(data)) as audio:
                fmt = (audio.getframerate(), audio.getnchannels(), audio.getsampwidth())
                if fmt != (48000, 2, 2) or not audio.getnframes():
                    raise SystemExit(f"Expected 48 kHz stereo PCM16 in {rel}")
print("VPK executable, assets, audio, LiveArea and archive checks passed.")
PY

ls -lh "$ROOT/build-vita/cocoon-vita.vpk" "$ROOT/build-shaderc/cocoon_shaderc.vpk"
echo "ALL VERIFICATION CHECKS PASSED!"
