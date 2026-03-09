#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$SCRIPT_DIR/inputbridge.c"
OUT="$SCRIPT_DIR/inputbridge.dll"
MINHOOK_DIR="$SCRIPT_DIR/../third_party/minhook"
CC="${CC:-i686-w64-mingw32-gcc}"

if ! command -v "$CC" >/dev/null 2>&1; then
  echo "Missing compiler: $CC" >&2
  echo "Install mingw-w64 toolchain first." >&2
  exit 1
fi

if [[ ! -d "$MINHOOK_DIR/include" || ! -d "$MINHOOK_DIR/src" ]]; then
  echo "Missing MinHook source at: $MINHOOK_DIR" >&2
  exit 1
fi

"$CC" \
  -O2 \
  -shared \
  -s \
  -Wall -Wextra \
  -I"$MINHOOK_DIR/include" \
  -I"$MINHOOK_DIR/src" \
  -o "$OUT" \
  "$SRC" \
  "$MINHOOK_DIR/src/buffer.c" \
  "$MINHOOK_DIR/src/hook.c" \
  "$MINHOOK_DIR/src/trampoline.c" \
  "$MINHOOK_DIR/src/hde/hde32.c" \
  -lws2_32

echo "Built: $OUT"
