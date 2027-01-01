#!/bin/bash
set -euo pipefail
trap 'rc=$?; echo "ERROR: build_j6plus_uefi.sh failed at line $LINENO (exit code $rc)" >&2' ERR

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC_MU="${MU_SRC:-$REPO_ROOT/repos/Mu-Silicium}"
SRC_ACPI="${ACPI_SRC:-$REPO_ROOT/repos/Silicium-ACPI}"
OUT_DIR="${OUT_DIR:-$REPO_ROOT/out}"
WORK_DIR="${WORK_DIR:-$HOME/j6_build}"
MU_DIR="$WORK_DIR/Mu-Silicium"
VENV_DIR="$WORK_DIR/venv"

mkdir -p "$WORK_DIR" "$OUT_DIR"

if [ ! -d "$SRC_MU" ]; then
    echo "ERROR: Mu-Silicium source not found at '$SRC_MU'. Clone it into repos/Mu-Silicium or set MU_SRC via WSLENV." >&2
    exit 1
fi
if [ ! -d "$SRC_ACPI" ]; then
    echo "ERROR: Silicium-ACPI source not found at '$SRC_ACPI'. Clone it into repos/Silicium-ACPI or set ACPI_SRC via WSLENV." >&2
    exit 1
fi
if ! command -v iasl >/dev/null 2>&1; then
    echo "ERROR: iasl (acpica-tools) not found in PATH; install acpica-tools before building." >&2
    exit 1
fi

echo "=== [1/6] Syncing Mu-Silicium and j6primelte UEFI overlay to ext4 ==="
if [ ! -d "$MU_DIR/.git" ]; then
    cp -a "$SRC_MU" "$MU_DIR"
else
    rsync -a --exclude='.git' --exclude='Build' --exclude='Binaries' --exclude='Common' --exclude='Mu_Basecore' --exclude='Silicium-ACPI' --exclude='Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl' "$SRC_MU/" "$MU_DIR/"
fi

# Overlay repository j6primeltePkg and device config if present
if [ -d "$REPO_ROOT/uefi/j6primeltePkg" ]; then
    rm -rf "$MU_DIR/Platforms/Samsung/j6primeltePkg"
    mkdir -p "$MU_DIR/Platforms/Samsung"
    cp -a "$REPO_ROOT/uefi/j6primeltePkg" "$MU_DIR/Platforms/Samsung/"
fi
if [ -f "$REPO_ROOT/uefi/Configs/j6primelte.toml" ]; then
    mkdir -p "$MU_DIR/Resources/Configs"
    cp -f "$REPO_ROOT/uefi/Configs/j6primelte.toml" "$MU_DIR/Resources/Configs/"
fi

echo "=== [2/6] Initializing Mu-Silicium submodules (shallow) ==="
cd "$MU_DIR"
rm -rf "$MU_DIR/Silicium-ACPI"
cp -a "$SRC_ACPI" "$MU_DIR/Silicium-ACPI"

# Overlay repository j6primelte / MSM8917 ACPI files if present
if [ -d "$REPO_ROOT/acpi/Platforms/Samsung/j6primelte" ]; then
    mkdir -p "$MU_DIR/Silicium-ACPI/Platforms/Samsung/j6primelte"
    cp -a "$REPO_ROOT/acpi/Platforms/Samsung/j6primelte/." "$MU_DIR/Silicium-ACPI/Platforms/Samsung/j6primelte/"
fi
if [ -d "$REPO_ROOT/acpi/Silicon/Qualcomm/MSM8917" ]; then
    mkdir -p "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/MSM8917"
    cp -a "$REPO_ROOT/acpi/Silicon/Qualcomm/MSM8917/." "$MU_DIR/Silicium-ACPI/Silicon/Qualcomm/MSM8917/"
fi

echo "=== [2b/6] Compiling j6primelte DSDT.asl -> DSDT.aml via iasl ==="
DSDT_DIR="$MU_DIR/Silicium-ACPI/Platforms/Samsung/j6primelte"
if [ ! -f "$DSDT_DIR/DSDT.asl" ]; then
    echo "ERROR: DSDT.asl not found at $DSDT_DIR/DSDT.asl" >&2
    exit 1
fi
(
    cd "$DSDT_DIR"
    rm -f DSDT.aml DSDT.hex
    if ! iasl -tc DSDT.asl; then
        echo "ERROR: iasl failed to compile $DSDT_DIR/DSDT.asl" >&2
        exit 1
    fi
    if [ ! -s DSDT.aml ]; then
        echo "ERROR: iasl produced empty or missing $DSDT_DIR/DSDT.aml" >&2
        exit 1
    fi
)
if [ -d "$REPO_ROOT/acpi/Platforms/Samsung/j6primelte" ]; then
    cp -f "$DSDT_DIR/DSDT.aml" "$REPO_ROOT/acpi/Platforms/Samsung/j6primelte/DSDT.aml"
    cp -f "$DSDT_DIR/DSDT.hex" "$REPO_ROOT/acpi/Platforms/Samsung/j6primelte/DSDT.hex"
fi
rm -rf "$MU_DIR/Build/j6primeltePkg/DEBUG_CLANGPDB/FV/Ffs/7E374E25-8E01-4FEE-87F2-390C23C606CDAcpiTables" \
       "$MU_DIR/Build/j6primeltePkg/DEBUG_CLANGPDB/AARCH64/j6primelte/AcpiTables"

SUBMODS=(
    "Binaries"
    "Common/Mu"
    "Common/Mu_OEM_Sample"
    "Mu_Basecore"
    "Silicon/Silicium/OpensslPkg/Library/OpensslLib/openssl"
)
for sm in "${SUBMODS[@]}"; do
    if [ ! -e "$MU_DIR/$sm/.git" ]; then
        echo "--- Fetching submodule: $sm ---"
        git submodule update --init --depth 1 "$sm" || git submodule update --init "$sm"
    else
        echo "--- Submodule already present: $sm ---"
    fi
done

echo "=== [3/6] Setting up Python venv and pip requirements ==="
if [ ! -d "$VENV_DIR" ]; then
    python3 -m venv "$VENV_DIR"
fi
# shellcheck disable=SC1091
source "$VENV_DIR/bin/activate"
pip install --upgrade pip wheel setuptools
if ! pip install -r "$MU_DIR/pip-requirements.txt"; then
    echo "ERROR: pip install -r pip-requirements.txt failed (Python: $(python3 --version 2>&1))" >&2
    exit 1
fi

echo "=== [4/6] Compiling BootShim + UEFI (j6primelte DEBUG) ==="
export CLANGPDB_AARCH64_PREFIX=aarch64-linux-gnu-
if ! python3 build_uefi.py -d j6primelte -r DEBUG; then
    echo "ERROR: build_uefi.py failed for j6primelte DEBUG" >&2
    exit 1
fi
if [ ! -s "$MU_DIR/Mu-j6primelte.img" ]; then
    echo "ERROR: Expected UEFI image missing or empty: $MU_DIR/Mu-j6primelte.img" >&2
    exit 1
fi

echo "=== [5/6] Copying outputs and appending SEANDROIDENFORCE ==="
cp -f "$MU_DIR/Mu-j6primelte.img" "$OUT_DIR/Mu-j6primelte-notrailer.img"
python3 - "$OUT_DIR/Mu-j6primelte-notrailer.img" "$OUT_DIR/Mu-j6primelte.img" <<'PY'
import sys
from pathlib import Path
src = Path(sys.argv[1])
dst = Path(sys.argv[2])
dst.write_bytes(src.read_bytes() + b"SEANDROIDENFORCE")
if not dst.exists() or dst.read_bytes()[-16:] != b"SEANDROIDENFORCE":
    print("ERROR: Failed to verify SEANDROIDENFORCE trailer on output image", file=sys.stderr)
    sys.exit(1)
print(f"Wrote {dst} ({dst.stat().st_size} bytes, SEANDROIDENFORCE verified)")
PY

FD_SRC="$MU_DIR/Build/j6primeltePkg/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd"
if [ -f "$FD_SRC" ]; then
    cp -f "$FD_SRC" "$OUT_DIR/SILICIUM_UEFI.fd"
fi

echo "=== [6/6] Done! ==="
ls -lh "$OUT_DIR"
