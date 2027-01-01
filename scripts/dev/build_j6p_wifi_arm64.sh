#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
KITCHEN="$(cd "$SCRIPT_DIR/../.." && pwd)"
DRV_ROOT="$KITCHEN/drivers"
COMMON="$DRV_ROOT/common"
WIFI="$DRV_ROOT/j6p_wcnss_wifi"
WDK_INC="$KITCHEN/tools/wdk_arm64/Include"
OUT="$DRV_ROOT/out_arm64/j6p_wcnss_wifi"
BUILD="/tmp/j6p_wifi_build"

rm -rf "$BUILD"
mkdir -p "$BUILD" "$OUT"

# Check clang resource dir for stdint.h / stddef.h
CLANG_RES="$(clang -print-resource-dir)"

# Create VFS overlay fixing case-insensitive lookup on Linux for WDK headers
# and providing two-stage NDIS_API_VERSION_AVAILABLE macro if MSVC token-pasting appears.
python3 - "$WDK_INC" "$BUILD" <<'PY'
import json, pathlib, sys
wdk_inc = pathlib.Path(sys.argv[1]).resolve()
build = pathlib.Path(sys.argv[2]).resolve()

# Copy mingw acpiioct.h into build/extra_inc/ if not in WDK km/
extra_inc = build / "extra_inc"
extra_inc.mkdir(parents=True, exist_ok=True)
if not (wdk_inc / "km/acpiioct.h").exists():
    mingw_acpi = pathlib.Path("/usr/share/mingw-w64/include/ddk/acpiioct.h").read_text()
    mingw_acpi = mingw_acpi.replace("_ANONYMOUS_UNION ", "").replace("_ANONYMOUS_STRUCT ", "")
    mingw_acpi = mingw_acpi.replace("DUMMYUNIONNAME;", ";").replace("DUMMYSTRUCTNAME;", ";")
    (extra_inc / "acpiioct.h").write_text(mingw_acpi)

# Check for MSVC token-pasting macro in ndis.h
ndis_h = wdk_inc / "km/ndis.h"
orig = ndis_h.read_bytes()
old = b"#define NDIS_API_VERSION_AVAILABLE(major,minor) ((((0x ## major) << 8) + (0x ## minor)) >= NDIS_MIN_API)"
fixed_ndis = None
if old in orig:
    rep = (b"#define JW_NDIS_HEX_(value) 0x ## value\n"
           b"#define JW_NDIS_HEX(value) JW_NDIS_HEX_(value)\n"
           b"#define NDIS_API_VERSION_AVAILABLE(major,minor) (((JW_NDIS_HEX(major) << 8) + JW_NDIS_HEX(minor)) >= NDIS_MIN_API)")
    fixed_ndis = build / "ndis-clang.h"
    fixed_ndis.write_bytes(orig.replace(old, rep))

def tree(directory):
    entries = []
    seen = set()
    for p in sorted(directory.iterdir()):
        low = p.name.lower()
        if low in seen:
            continue
        seen.add(low)
        if p.is_dir():
            entries.append({"type": "directory", "name": p.name, "contents": tree(p)})
        elif p.is_file():
            ext = fixed_ndis if (fixed_ndis and p.resolve() == ndis_h.resolve()) else p.resolve()
            entries.append({"type": "file", "name": p.name, "external-contents": str(ext)})
    return entries

overlay = build / "wdk-vfs.json"
overlay.write_text(json.dumps({
    "version": 0,
    "case-sensitive": False,
    "use-external-names": False,
    "roots": [{"type": "directory", "name": str(wdk_inc), "contents": tree(wdk_inc)}]
}) + "\n")
print(f"VFS overlay written ({len(orig)} B ndis.h, patched={'YES' if fixed_ndis else 'NO'})")
PY

echo "=== [1/4] Generating ARM64 import libs from real 22000.318 .def files ==="
llvm-dlltool -m arm64 -d "$COMMON/ntoskrnl.def" -l "$BUILD/ntoskrnl.lib"
llvm-dlltool -m arm64 -d "$COMMON/ndis.def"     -l "$BUILD/ndis.lib"

CFLAGS=(
    --target=aarch64-pc-windows-msvc
    -std=c11 -O2 -ffreestanding -fno-builtin
    -fno-stack-protector -mno-outline-atomics -fno-omit-frame-pointer
    -fms-extensions -fms-compatibility -fms-compatibility-version=19.30
    -Wall -Wextra
    -Wno-deprecated-declarations -Wno-pragma-pack -Wno-multichar
    -Wno-ignored-attributes -Wno-unknown-pragmas -Wno-microsoft-anon-tag
    -Wno-microsoft-enum-value -Wno-unused-parameter -Wno-visibility
    -Wno-incompatible-pointer-types-discards-qualifiers
    -D_WIN64 -D_M_ARM64 -D_ARM64_ -D_KERNEL_MODE
    -DNDIS_MINIPORT_DRIVER=1 -DNDIS640_MINIPORT=1
    -DNTDDI_VERSION=0x0A00000B -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
    -ivfsoverlay "$BUILD/wdk-vfs.json"
    -isystem "$CLANG_RES/include"
    -isystem "$WDK_INC/km"
    -isystem "$WDK_INC/shared"
    -isystem "$WDK_INC/km/crt"
    -isystem "$BUILD/extra_inc"
    -I"$WIFI/core"
    -I"$WIFI/ndis"
)

echo "=== [2/4] Compiling core + NDIS 6.40 + ABI asserts (ARM64) ==="
OBJS=()
CORE_NAMES=(ctrl smd session hal cfg dxe link bss rx tx scan bss_cache dma_engine station prima security radio)
for name in "${CORE_NAMES[@]}"; do
    src="$WIFI/core/wcnss_${name}.c"
    obj="$BUILD/wcnss_${name}.obj"
    clang "${CFLAGS[@]}" -c "$src" -o "$obj"
    OBJS+=("$obj")
done

for name in miniport native_wifi oids connection jw_log j6p_abi_asserts; do
    src="$WIFI/ndis/${name}.c"
    obj="$BUILD/${name}.obj"
    clang "${CFLAGS[@]}" -c "$src" -o "$obj"
    OBJS+=("$obj")
done

echo "=== [3/4] Linking j6p_wcnss_wifi.sys (ARM64) ==="
lld-link /MACHINE:ARM64 /SUBSYSTEM:NATIVE,10.00 /TSAWARE:NO /DRIVER /INTEGRITYCHECK /NODEFAULTLIB \
    /BASE:0x1C0000000 /DYNAMICBASE /HIGHENTROPYVA /FIXED:NO \
    /ENTRY:DriverEntry /OPT:REF /OPT:ICF \
    /OUT:"$OUT/j6p_wcnss_wifi.sys" \
    /MAP:"$BUILD/j6p_wcnss_wifi.map" \
    "${OBJS[@]}" "$BUILD/ntoskrnl.lib" "$BUILD/ndis.lib"

cp -f "$WIFI/ndis/j6p_wcnss_wifi.inf" "$OUT/j6p_wcnss_wifi.inf"
echo "=== [4/4] Unsigned ARM64 driver built ==="
ls -lh "$OUT/"
