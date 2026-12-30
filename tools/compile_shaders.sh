#!/usr/bin/env bash
# Compiles shaders/cg/*.cg into precompiled shaders/gxp/*.gxp inside Vita3K
# using Sony's libshacccg.suprx (which stays ONLY on the dev machine in Vita3K's ur0:data/).
# Never commit libshacccg.suprx to this repository!
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
export VITASDK="${VITASDK:-/home/antigravity/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

VITA3K_BIN="${VITA3K_BIN:-$(command -v Vita3K || true)}"
VITA3K_FS="${VITA3K_FS:-$HOME/.local/share/Vita3K/Vita3K/ux0}"
SHADERC_BUILD="$ROOT/build-shaderc"

echo "[1/4] Generating embedded Cg header for shaderc..."
python3 "$ROOT/tools/shaderc/embed_cg.py" "$ROOT/shaders/cg" "$SHADERC_BUILD/cg_sources.hpp"

echo "[2/4] Building shaderc VPK (CCNSDR001) with VitaSDK..."
cmake -S "$ROOT/tools/shaderc" -B "$SHADERC_BUILD" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build "$SHADERC_BUILD" -j"$(nproc)"

VPK="$SHADERC_BUILD/cocoon_shaderc.vpk"
echo "Built shaderc VPK: $VPK"

if [[ -z "$VITA3K_BIN" ]]; then
  echo ""
  echo "Vita3K binary not found in PATH. To compile .gxp binaries on your dev machine:"
  echo "  1. Place your own libshacccg.suprx into Vita3K's ur0/data/libshacccg.suprx (never commit it)."
  echo "  2. Set VITA3K_BIN and VITA3K_FS and re-run ./tools/compile_shaders.sh"
  echo "     (Or install $VPK in Vita3K, run CCNSDR001, and copy ux0/data/cocoon_shaderc/*.gxp into shaders/gxp/)"
  exit 0
fi

APP_DIR="$VITA3K_FS/app/CCNSDR001"
OUT_DIR="$VITA3K_FS/data/cocoon_shaderc"
rm -rf "$APP_DIR" "$OUT_DIR"
mkdir -p "$APP_DIR"
unzip -q -o "$VPK" -d "$APP_DIR"

echo "[3/4] Running CCNSDR001 inside Vita3K..."
"$VITA3K_BIN" -r CCNSDR001 > "$SHADERC_BUILD/vita3k.log" 2>&1 &
V3K_PID=$!

for _ in $(seq 1 120); do
  if [[ -f "$OUT_DIR/report.txt" ]] && grep -q "DONE" "$OUT_DIR/report.txt"; then
    break
  fi
  sleep 1
done

kill "$V3K_PID" 2>/dev/null || true
wait "$V3K_PID" 2>/dev/null || true

if [[ ! -f "$OUT_DIR/report.txt" ]]; then
  echo "ERROR: shaderc did not produce $OUT_DIR/report.txt" >&2
  exit 1
fi

cat "$OUT_DIR/report.txt"
grep -q "DONE failed=0" "$OUT_DIR/report.txt" || { echo "ERROR: Shader compilation reported failures!" >&2; exit 1; }

echo "[4/4] Copying compiled .gxp binaries to shaders/gxp/..."
mkdir -p "$ROOT/shaders/gxp"
rm -f "$ROOT/shaders/gxp"/*.gxp
cp "$OUT_DIR"/*.gxp "$ROOT/shaders/gxp/"
ls -lh "$ROOT/shaders/gxp/"
