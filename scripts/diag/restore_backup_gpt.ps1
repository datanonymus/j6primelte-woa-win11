<#
.SYNOPSIS
    Restores the Backup GPT on Samsung Galaxy J6+ (SM-J610F / j6primelte, 32 GB & 64 GB)
    to match the stock Primary GPT (from verified backup gpt_first_2mb.bin), then reads
    back and verifies BOTH GPT copies match 100%.
#>
[CmdletBinding()]
param(
    [string]$BackupGptBin = ".\backups\gpt_first_2mb.bin",
    [string]$AdbPath = "adb"
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path -LiteralPath $BackupGptBin)) { throw "Backup GPT file not found: $BackupGptBin" }
if (-not (Test-Path -LiteralPath $AdbPath)) {
    $cmd = Get-Command adb -ErrorAction SilentlyContinue
    if ($cmd) { $AdbPath = $cmd.Source } else { throw "adb.exe not found: $AdbPath" }
}

$ScratchDir = ".\out"
if (-not (Test-Path -LiteralPath $ScratchDir)) { New-Item -ItemType Directory -Path $ScratchDir -Force | Out-Null }
$StockBakFile = Join-Path $ScratchDir "stock_backup_gpt_33sec.bin"
$VerifyPriB64 = Join-Path $ScratchDir "_verify_pri.b64"
$VerifyBakB64 = Join-Path $ScratchDir "_verify_bak.b64"

Write-Host "[1/3] Building exact 33-sector stock Backup GPT from $BackupGptBin..."
$bakEntryLba = python -c @"
import struct, zlib
raw = open(r'$BackupGptBin', 'rb').read()
pri_hdr = bytearray(raw[512:1024])
entries = raw[1024:1024 + 128*128]
sig, rev, hs, hcrc, res, cur, bak, fu, lu, dg, pel, ne, es, ecrc = struct.unpack_from('<8sIIIIQQQQ16sQIII', pri_hdr, 0)
assert sig == b'EFI PART' and hs == 92 and ne == 128 and es == 128
calc_ecrc = zlib.crc32(entries) & 0xFFFFFFFF
assert calc_ecrc == ecrc, f'Primary entries CRC mismatch: {calc_ecrc:#x} != {ecrc:#x}'
bak_hdr = bytearray(pri_hdr)
bak_entry_lba = bak - 32
struct.pack_into('<Q', bak_hdr, 24, bak)
struct.pack_into('<Q', bak_hdr, 32, 1)
struct.pack_into('<Q', bak_hdr, 72, bak_entry_lba)
struct.pack_into('<I', bak_hdr, 88, calc_ecrc)
struct.pack_into('<I', bak_hdr, 16, 0)
new_hcrc = zlib.crc32(bytes(bak_hdr[:hs])) & 0xFFFFFFFF
struct.pack_into('<I', bak_hdr, 16, new_hcrc)
out = entries + bytes(bak_hdr)
assert len(out) == 33 * 512
open(r'$StockBakFile', 'wb').write(out)
print(bak_entry_lba)
"@
if ($LASTEXITCODE -ne 0 -or $bakEntryLba -notmatch '^\d+$') {
    throw "Python failed to build stock Backup GPT (got '$bakEntryLba')"
}
$bakEntryLba = [int64]($bakEntryLba.Trim())
Write-Host "  Computed Backup GPT entry start LBA = $bakEntryLba (33 sectors)."

Write-Host "[2/3] Writing stock Backup GPT to /dev/block/mmcblk0 LBA $bakEntryLba..$($bakEntryLba + 32)..."
& $AdbPath push $StockBakFile /tmp/stock_bak_gpt.bin
if ($LASTEXITCODE -ne 0) { throw "adb push failed" }
& $AdbPath shell "dd if=/tmp/stock_bak_gpt.bin of=/dev/block/mmcblk0 bs=512 seek=$bakEntryLba count=33 && sync && rm -f /tmp/stock_bak_gpt.bin"
if ($LASTEXITCODE -ne 0) { throw "dd write failed" }

Write-Host "[3/3] Reading back BOTH Primary GPT (LBA 1..33) and Backup GPT (LBA $bakEntryLba..$($bakEntryLba + 32)) to verify parity..."
& $AdbPath shell "dd if=/dev/block/mmcblk0 bs=512 skip=1 count=33 2>/dev/null | base64" | Out-File -Encoding ascii $VerifyPriB64
& $AdbPath shell "dd if=/dev/block/mmcblk0 bs=512 skip=$bakEntryLba count=33 2>/dev/null | base64" | Out-File -Encoding ascii $VerifyBakB64

try {
    python -c @"
import base64, struct, uuid, zlib
pri = base64.b64decode(open(r'$VerifyPriB64').read())
bak = base64.b64decode(open(r'$VerifyBakB64').read())
assert len(pri) == 33*512 and len(bak) == 33*512
pri_hdr, pri_ent = pri[:512], pri[512:]
bak_ent, bak_hdr = bak[:32*512], bak[32*512:]
for name, hdr, ent in (('PRIMARY', pri_hdr, pri_ent), ('BACKUP', bak_hdr, bak_ent)):
    sig, rev, hs, hcrc, res, cur, alt, fu, lu, dg, pel, ne, es, ecrc = struct.unpack_from('<8sIIIIQQQQ16sQIII', hdr, 0)
    assert sig == b'EFI PART', f'{name} bad sig'
    t = bytearray(hdr); struct.pack_into('<I', t, 16, 0)
    ch = zlib.crc32(bytes(t[:hs])) & 0xFFFFFFFF
    ce = zlib.crc32(ent) & 0xFFFFFFFF
    assert ch == hcrc, f'{name} hdr CRC mismatch {ch:#x} != {hcrc:#x}'
    assert ce == ecrc, f'{name} ent CRC mismatch {ce:#x} != {ecrc:#x}'
    print(f'{name:7s}: OK cur={cur} alt={alt} ent_lba={pel} disk_guid={str(uuid.UUID(bytes_le=dg)).upper()} hcrc={hcrc:#010x} ecrc={ecrc:#010x}')
assert pri_ent == bak_ent, 'Primary and Backup partition entry arrays DIFFER!'
for idx in (49, 52):
    off = idx * 128
    ug = str(uuid.UUID(bytes_le=pri_ent[off+16:off+32])).upper()
    s, e = struct.unpack_from('<QQ', pri_ent, off+32)
    nm = pri_ent[off+56:off+128].decode('utf-16le').rstrip('\x00')
    print(f'  MATCH p{idx+1}: {nm:10s} {s}..{e} ({e-s+1} sec) guid={ug}')
print('PRIMARY == BACKUP GPT PARITY VERIFIED 100%!')
"@
    if ($LASTEXITCODE -ne 0) { throw "GPT parity verification failed" }
} finally {
    Remove-Item -Path $VerifyPriB64, $VerifyBakB64 -Force -ErrorAction SilentlyContinue
}
