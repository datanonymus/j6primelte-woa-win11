#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
DRV_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)/drivers"
COMMON="$DRV_ROOT/common"
OUT="$DRV_ROOT/out_arm64"
BUILD="/tmp/j6p_drv_build"

BUILD_TARGET="${1:-all}"

mkdir -p "$BUILD" "$OUT/sec_ts_touch" "$OUT/j6p_buttons" "$OUT/j6p_gpt_filter" "$OUT/j6p_battery" "$OUT/j6p_backlight" "$OUT/j6p_cajon_audio"

echo "=== [1/8] Generating ARM64 import libs from verified .def files ==="
llvm-dlltool -m arm64 -d "$COMMON/ntoskrnl.def" -l "$BUILD/ntoskrnl.lib"
llvm-dlltool -m arm64 -d "$COMMON/hidclass.def" -l "$BUILD/hidclass.lib"
llvm-dlltool -m arm64 -d "$COMMON/battc.def"    -l "$BUILD/battc.lib"
llvm-dlltool -m arm64 -d "$COMMON/portcls.def"  -l "$BUILD/portcls.lib"

CFLAGS=(
    --target=aarch64-w64-mingw32
    -std=c11 -O2 -Wall -Wextra -Werror
    -ffreestanding -fno-builtin -fno-stack-protector -mno-outline-atomics
    -fno-omit-frame-pointer -D_WIN64 -D_M_ARM64 -D_ARM64_ -D_KERNEL_MODE
    -I"$COMMON"
)

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "sec_ts_touch" ]; then
echo "=== [2/8] Compiling sec_ts_touch.sys (ARM64) ==="
clang "${CFLAGS[@]}" -c "$DRV_ROOT/sec_ts_touch/sec_ts_touch.c" -o "$BUILD/sec_ts_touch.obj"
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/sec_ts_touch/sec_ts_touch.sys" \
    "$BUILD/sec_ts_touch.obj" "$BUILD/ntoskrnl.lib" "$BUILD/hidclass.lib"
cp -f "$DRV_ROOT/sec_ts_touch/sec_ts_touch.inf" "$OUT/sec_ts_touch/"
fi

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "j6p_buttons" ]; then
echo "=== [3/8] Compiling j6p_buttons.sys (ARM64) ==="
clang "${CFLAGS[@]}" -c "$DRV_ROOT/j6p_buttons/j6p_buttons.c" -o "$BUILD/j6p_buttons.obj"
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_buttons/j6p_buttons.sys" \
    "$BUILD/j6p_buttons.obj" "$BUILD/ntoskrnl.lib" "$BUILD/hidclass.lib"
cp -f "$DRV_ROOT/j6p_buttons/j6p_buttons.inf" "$OUT/j6p_buttons/"
fi

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "j6p_gpt_filter" ]; then
echo "=== [4/8] Compiling j6p_gpt_filter.sys (ARM64, boot-start Start=0) ==="
clang "${CFLAGS[@]}" -c "$DRV_ROOT/j6p_gpt_filter/j6p_gpt_filter.c" -o "$BUILD/j6p_gpt_filter.obj"
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_gpt_filter/j6p_gpt_filter.sys" \
    "$BUILD/j6p_gpt_filter.obj" "$BUILD/ntoskrnl.lib"
fi

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "j6p_battery" ]; then
echo "=== [5/8] Compiling j6p_battery.sys (ARM64) ==="
clang "${CFLAGS[@]}" -c "$DRV_ROOT/j6p_battery/j6p_battery.c" -o "$BUILD/j6p_battery.obj"
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_battery/j6p_battery.sys" \
    "$BUILD/j6p_battery.obj" "$BUILD/ntoskrnl.lib" "$BUILD/battc.lib"
cp -f "$DRV_ROOT/j6p_battery/j6p_battery.inf" "$OUT/j6p_battery/"
fi

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "j6p_backlight" ]; then
echo "=== [6/8] Compiling j6p_backlight.sys (ARM64) ==="
clang "${CFLAGS[@]}" -c "$DRV_ROOT/j6p_backlight/j6p_backlight.c" -o "$BUILD/j6p_backlight.obj"
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_backlight/j6p_backlight.sys" \
    "$BUILD/j6p_backlight.obj" "$BUILD/ntoskrnl.lib"
cp -f "$DRV_ROOT/j6p_backlight/j6p_backlight.inf" "$OUT/j6p_backlight/"
fi

if [ "$BUILD_TARGET" = "all" ] || [ "$BUILD_TARGET" = "j6p_cajon_audio" ]; then
echo "=== [7/8] Compiling j6p_cajon_audio.sys (ARM64, WaveRT/PortCls, NOT_PAGED) ==="
AUD_DIR="$DRV_ROOT/j6p_cajon_audio"
for src in j6p_audio_wavert.c j6p_audio_transport.c q6_pcm.c cajon_speaker.c; do
    clang "${CFLAGS[@]}" -I"$AUD_DIR" -c "$AUD_DIR/$src" -o "$BUILD/${src%.c}.obj"
done
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /SECTION:.text,ERP /SECTION:.rdata,RP /SECTION:.data,RWP \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_cajon_audio/j6p_cajon_audio.sys" \
    "$BUILD/j6p_audio_wavert.obj" "$BUILD/j6p_audio_transport.obj" \
    "$BUILD/q6_pcm.obj" "$BUILD/cajon_speaker.obj" \
    "$BUILD/ntoskrnl.lib" "$BUILD/portcls.lib"
cp -f "$AUD_DIR/j6p_cajon_audio.inf" "$OUT/j6p_cajon_audio/"
fi

echo "=== [8/8] Done! ==="
ls -lh "$OUT/j6p_cajon_audio/"
