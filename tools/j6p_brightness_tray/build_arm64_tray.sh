#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
OUT_DIR="$REPO_ROOT/drivers/out_arm64/j6p_backlight"

mkdir -p "$OUT_DIR"

# Locate llvm-mingw ARM64 toolchain
if [ -n "${LLVM_MINGW_BIN:-}" ]; then
    BIN="$LLVM_MINGW_BIN"
elif command -v aarch64-w64-mingw32-clang >/dev/null 2>&1; then
    BIN="$(dirname "$(command -v aarch64-w64-mingw32-clang)")"
elif [ -d "/mnt/d/Galaxy J2 Pro Kitchen/J250F_RT_Remake/tools/llvm-mingw/bin" ]; then
    BIN="/mnt/d/Galaxy J2 Pro Kitchen/J250F_RT_Remake/tools/llvm-mingw/bin"
else
    echo "ERROR: aarch64-w64-mingw32-clang not found. Set LLVM_MINGW_BIN." >&2
    exit 1
fi

CC="$BIN/aarch64-w64-mingw32-clang"
RC="$BIN/aarch64-w64-mingw32-windres"
IS_WIN_TOOL=0
if [ ! -x "$CC" ] && [ -x "${CC}.exe" ]; then CC="${CC}.exe"; IS_WIN_TOOL=1; fi
if [ ! -x "$RC" ] && [ -x "${RC}.exe" ]; then RC="${RC}.exe"; fi

if [ "$IS_WIN_TOOL" -eq 1 ] && command -v wslpath >/dev/null 2>&1; then
    RES_PATH="$OUT_DIR/.j6p_brightness_tray.res"
    trap 'rm -f "$RES_PATH"' EXIT
    W_RC="$(wslpath -w "$SCRIPT_DIR/j6p_brightness_tray.rc")"
    W_RES="$(wslpath -w "$RES_PATH")"
    W_SRC="$(wslpath -w "$SCRIPT_DIR/j6p_brightness_tray.c")"
    W_OUT="$(wslpath -w "$OUT_DIR/j6p_brightness_tray.exe")"
    W_INC="$(wslpath -w "$SCRIPT_DIR")"
    "$RC" -O coff -I "$W_INC" -i "$W_RC" -o "$W_RES"
    "$CC" \
        -std=c11 -Os -Wall -Wextra -Werror \
        -mwindows -municode -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN \
        -ffunction-sections -fdata-sections -Wl,--gc-sections -s \
        "$W_SRC" "$W_RES" -o "$W_OUT" \
        -lkernel32 -luser32 -lgdi32 -lgdiplus -lshell32 -ladvapi32
else
    BUILD_DIR="/tmp/j6p_brightness_tray_build"
    mkdir -p "$BUILD_DIR"
    "$RC" -O coff -I "$SCRIPT_DIR" -i "$SCRIPT_DIR/j6p_brightness_tray.rc" -o "$BUILD_DIR/j6p_brightness_tray.res"
    "$CC" \
        -std=c11 -Os -Wall -Wextra -Werror \
        -mwindows -municode -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN \
        -ffunction-sections -fdata-sections -Wl,--gc-sections -s \
        "$SCRIPT_DIR/j6p_brightness_tray.c" \
        "$BUILD_DIR/j6p_brightness_tray.res" \
        -o "$OUT_DIR/j6p_brightness_tray.exe" \
        -lkernel32 -luser32 -lgdi32 -lgdiplus -lshell32 -ladvapi32
fi

ls -lh "$OUT_DIR/j6p_brightness_tray.exe"
