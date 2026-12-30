#!/usr/bin/env bash
# Build the Vita VPK and launch it in a pinned Vita3K build (Vulkan or OpenGL).
# Never treat Vita3K timings/FPS as real PS Vita performance!
#
# Usage:
#   ./tools/run_vita3k.sh [--backend vulkan|opengl] [--mock] [--screenshot out.png]
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
source "$ROOT/tools/vita3k_pin.env"

BACKEND="${VITA3K_BACKEND:-vulkan}"
MOCK_FLAG=""
SHOT_OUT=""
WAIT_SEC="${VITA3K_WAIT_SEC:-5}"

while [[ $# -gt 0 ]]; do
  case "$1" in
    --backend) BACKEND="$2"; shift 2 ;;
    --mock) MOCK_FLAG="-DCOCOON_DEFAULT_MOCK_MODE=ON"; shift ;;
    --screenshot) SHOT_OUT="$2"; shift 2 ;;
    --wait) WAIT_SEC="$2"; shift 2 ;;
    *) echo "Unknown arg: $1" >&2; exit 1 ;;
  esac
done

export VITASDK="${VITASDK:-/home/antigravity/vitasdk}"
export PATH="$VITASDK/bin:$PATH"

BUILD_DIR="$ROOT/build-vita"
cmake -S "$ROOT" -B "$BUILD_DIR" \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  $MOCK_FLAG
cmake --build "$BUILD_DIR" -j"$(nproc)"

VPK="$BUILD_DIR/cocoon-vita.vpk"
if [[ ! -f "$VPK" ]]; then
  echo "ERROR: Expected VPK not found at $VPK" >&2
  exit 1
fi

VITA3K_BIN="${VITA3K_BIN:-$(command -v Vita3K || true)}"
if [[ -z "$VITA3K_BIN" ]]; then
  echo "Built VPK cleanly at: $VPK"
  echo "Vita3K binary not found in PATH (set VITA3K_BIN to launch automatically)."
  echo "Pinned Vita3K target: ${VITA3K_PINNED_RELEASE} (${VITA3K_PINNED_DATE}), backend=${BACKEND}"
  exit 0
fi

# Vita3K renderer override flag (--backend-renderer Vulkan|OpenGL)
V3K_RENDERER="Vulkan"
if [[ "${BACKEND,,}" == "opengl" ]]; then
  V3K_RENDERER="OpenGL"
fi

echo "Launching $VPK in Vita3K (${V3K_RENDERER})..."
"$VITA3K_BIN" --backend-renderer "$V3K_RENDERER" --fullscreen false "$VPK" > "$BUILD_DIR/vita3k_${BACKEND}.log" 2>&1 &
V3K_PID=$!

if [[ -n "$SHOT_OUT" ]]; then
  sleep "$WAIT_SEC"
  if command -v import >/dev/null 2>&1; then
    import -window root "$SHOT_OUT" || true
  elif command -v xwd >/dev/null 2>&1; then
    xwd -root -silent | python3 -c "import sys; print('Captured xwd')" || true
  fi
  kill "$V3K_PID" 2>/dev/null || true
  wait "$V3K_PID" 2>/dev/null || true
  echo "Captured Vita3K (${V3K_RENDERER}) session -> $SHOT_OUT"
else
  wait "$V3K_PID"
fi
