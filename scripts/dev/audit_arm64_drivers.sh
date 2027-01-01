#!/bin/bash
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
if [ -z "${REF_DIR:-}" ]; then
    if [ -d "$REPO_ROOT/reference/win11_arm64_ref" ]; then
        REF_DIR="$REPO_ROOT/reference/win11_arm64_ref"
    elif [ -d "$REPO_ROOT/../../reference/win11_arm64_ref" ]; then
        REF_DIR="$(cd "$REPO_ROOT/../../reference/win11_arm64_ref" && pwd)"
    else
        REF_DIR="$REPO_ROOT/reference/win11_arm64_ref"
    fi
fi
[ -f "$HOME/j6_build/venv/bin/activate" ] && source "$HOME/j6_build/venv/bin/activate" || true
REPO_ROOT="$REPO_ROOT" REF_DIR="$REF_DIR" python3 - <<'PY'
import pefile
import os, sys

REF_DIR = os.environ["REF_DIR"]
DRV_DIR = os.environ["REPO_ROOT"] + "/drivers/out_arm64"

def load_exports(path):
    pe = pefile.PE(path, fast_load=True)
    pe.parse_data_directories(directories=[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"]])
    return {e.name.decode() for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}

exports = {
    "ntoskrnl.exe": load_exports(f"{REF_DIR}/ntoskrnl.exe"),
    "hidclass.sys": load_exports(f"{REF_DIR}/hidclass.sys"),
    "ndis.sys":     load_exports(f"{REF_DIR}/ndis.sys"),
}
if os.path.exists(f"{REF_DIR}/battc.sys"):
    exports["battc.sys"] = load_exports(f"{REF_DIR}/battc.sys")
if os.path.exists(f"{REF_DIR}/portcls.sys"):
    exports["portcls.sys"] = load_exports(f"{REF_DIR}/portcls.sys")
print(f"Loaded real Win11 22000.318 ARM64 exports: ntoskrnl={len(exports['ntoskrnl.exe'])}, hidclass={len(exports['hidclass.sys'])}, ndis={len(exports['ndis.sys'])}, battc={len(exports.get('battc.sys', []))}, portcls={len(exports.get('portcls.sys', []))}")

targets = [
    f"{DRV_DIR}/sec_ts_touch/sec_ts_touch.sys",
    f"{DRV_DIR}/j6p_buttons/j6p_buttons.sys",
    f"{DRV_DIR}/j6p_gpt_filter/j6p_gpt_filter.sys",
    f"{DRV_DIR}/j6p_wcnss_wifi/j6p_wcnss_wifi.sys",
]
if os.path.exists(f"{DRV_DIR}/j6p_battery/j6p_battery.sys"):
    targets.append(f"{DRV_DIR}/j6p_battery/j6p_battery.sys")
if os.path.exists(f"{DRV_DIR}/j6p_backlight/j6p_backlight.sys"):
    targets.append(f"{DRV_DIR}/j6p_backlight/j6p_backlight.sys")
if os.path.exists(f"{DRV_DIR}/j6p_cajon_audio/j6p_cajon_audio.sys"):
    targets.append(f"{DRV_DIR}/j6p_cajon_audio/j6p_cajon_audio.sys")

failed = False
for path in targets:
    pe = pefile.PE(path)
    name = path.split("/")[-1]
    mach = pe.FILE_HEADER.Machine
    magic = pe.OPTIONAL_HEADER.Magic
    subsys = pe.OPTIONAL_HEADER.Subsystem
    dllchar = pe.OPTIONAL_HEADER.DllCharacteristics
    csum_ok = pe.verify_checksum()
    sec_dir = pe.OPTIONAL_HEADER.DATA_DIRECTORY[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_SECURITY"]]
    has_sig = (sec_dir.VirtualAddress != 0 and sec_dir.Size > 0)
    reloc_dir = pe.OPTIONAL_HEADER.DATA_DIRECTORY[pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_BASERELOC"]]
    relocs_stripped = bool(pe.FILE_HEADER.Characteristics & 0x0001)
    has_reloc = (reloc_dir.VirtualAddress != 0 and reloc_dir.Size > 0 and not relocs_stripped)
    tsaware = bool(dllchar & 0x8000)

    print(f"\n=== Audit: {name} ===")
    print(f"  Machine:          0x{mach:04X} ({'OK ARM64' if mach == 0xAA64 else 'FAIL'})")
    print(f"  PE32+ Magic:      0x{magic:04X} ({'OK PE32+' if magic == 0x20B else 'FAIL'})")
    print(f"  Subsystem:        {subsys} ({'OK NATIVE' if subsys == 1 else 'FAIL'})")
    print(f"  DllChar:          0x{dllchar:04X} (FORCE_INTEGRITY={'OK' if (dllchar & 0x0080) else 'FAIL'}, TSAWARE={'FAIL (0x8000 set!)' if tsaware else 'OK CLEAR'})")
    print(f"  BaseReloc:        va=0x{reloc_dir.VirtualAddress:X} size={reloc_dir.Size} stripped={relocs_stripped} ({'OK RELOC' if has_reloc else 'FAIL'})")
    print(f"  Checksum valid:   {csum_ok} (0x{pe.OPTIONAL_HEADER.CheckSum:08X})")
    print(f"  Security Dir:     off=0x{sec_dir.VirtualAddress:X} size={sec_dir.Size} ({'OK SIGNED' if has_sig else 'FAIL'})")
    if name == "j6p_cajon_audio.sys":
        sec_info = []
        not_paged_ok = True
        for sec in pe.sections:
            sname = sec.Name.rstrip(b"\x00").decode(errors="ignore")
            is_np = bool(sec.Characteristics & 0x08000000) # IMAGE_SCN_MEM_NOT_PAGED
            sec_info.append(f"{sname}:{'NP' if is_np else 'PG'}")
            if sname in (".text", ".rdata", ".data") and not is_np:
                not_paged_ok = False
            if sname in ("PAGE", "INIT"):
                not_paged_ok = False
        print(f"  Sections:         {', '.join(sec_info)} (NOT_PAGED={'OK' if not_paged_ok else 'FAIL'})")
        if not not_paged_ok:
            failed = True

    if mach != 0xAA64 or magic != 0x20B or subsys != 1 or not (dllchar & 0x0080) or tsaware or not csum_ok or not has_sig or not has_reloc:
        failed = True

    total_imp = 0
    missing = []
    for entry in pe.DIRECTORY_ENTRY_IMPORT:
        dll = entry.dll.decode().lower()
        exp = exports.get(dll)
        if exp is None:
            print(f"  FAIL: unexpected imported DLL: {dll}")
            failed = True
            continue
        dll_syms = []
        for imp in entry.imports:
            sname = imp.name.decode() if imp.name else f"ord#{imp.ordinal}"
            dll_syms.append(sname)
            total_imp += 1
            if sname not in exp:
                missing.append((dll, sname))
        print(f"  Imports from {dll} ({len(dll_syms)}): {', '.join(dll_syms)}")

    if missing:
        print(f"  FAIL MISSING EXPORTS: {missing}")
        failed = True
    else:
        print(f"  Export match:     OK ({total_imp}/{total_imp} symbols verified in real 22000.318 binaries)")

if failed:
    sys.exit(1)
print("\nALL AUDITS PASSED!")
PY
