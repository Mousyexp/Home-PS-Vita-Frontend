#!/usr/bin/env bash
# End-to-end verification: Desktop build + 19 unit tests + PS Vita VPK + shaderc VPK + VPK hygiene audit.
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

echo "=== [4/4] Auditing VPK contents (zero .suprx/.skprx/.apk allowed) ==="
if unzip -l "$ROOT/build-vita/cocoon-vita.vpk" | grep -iE '\.(suprx|skprx|apk)$'; then
  echo "ERROR: Prohibited file found inside cocoon-vita.vpk!" >&2
  exit 1
fi

ls -lh "$ROOT/build-vita/cocoon-vita.vpk" "$ROOT/build-shaderc/cocoon_shaderc.vpk"
echo "ALL VERIFICATION CHECKS PASSED!"
