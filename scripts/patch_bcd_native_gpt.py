#!/usr/bin/env python3
"""
Converts VHD-backed GPT partition device elements inside a Windows BCD registry
hive into pure native GPT partition device elements (0x58 bytes), stripping any
embedded host VHD parent locator path (which otherwise causes 0xc000000e on real
hardware).

Layout verified byte-for-byte against Windows 11 26100 bcdedit.exe output:
  +0x00: 16B  NULL AdditionalOptions GUID
  +0x10:  4B  DeviceType = 6 (PARTITION_EX)
  +0x14:  4B  Flags      = 0
  +0x18:  4B  Size       = 0x48 (total Element length = 0x10 + 0x48 = 0x58)
  +0x1C:  4B  Pad        = 0
  +0x20: 16B  PartitionGUID (bytes_le)
  +0x30:  4B  PartitionType = 0 (native, no nested VHD parent locator)
  +0x34:  4B  SignatureType = 0 (GPT)
  +0x38: 16B  DiskGUID (bytes_le)
  +0x48: 16B  Reserved = 0
"""

import argparse
import struct
import sys
import uuid


def make_native_gpt_element(disk_guid: uuid.UUID, part_guid: uuid.UUID) -> bytes:
    buf = bytearray(0x58)
    struct.pack_into("<IIII", buf, 0x10, 6, 0, 0x48, 0)
    buf[0x20:0x30] = part_guid.bytes_le
    struct.pack_into("<II", buf, 0x30, 0, 0)
    buf[0x38:0x48] = disk_guid.bytes_le
    return bytes(buf)


def regf_checksum(data: bytes) -> int:
    csum = 0
    for i in range(0, 0x1FC, 4):
        csum ^= struct.unpack_from("<I", data, i)[0]
    if csum == 0xFFFFFFFF:
        return 0xFFFFFFFE
    if csum == 0:
        return 1
    return csum


def patch_bcd_file(src_path: str, dst_path: str, disk_guid_s: str, esp_guid_s: str, win_guid_s: str) -> None:
    disk_guid = uuid.UUID(disk_guid_s)
    esp_guid = uuid.UUID(esp_guid_s)
    win_guid = uuid.UUID(win_guid_s)
    allowed_parts = {esp_guid.bytes_le: esp_guid, win_guid.bytes_le: win_guid}

    data = bytearray(open(src_path, "rb").read())
    if data[:4] != b"regf":
        raise ValueError(f"{src_path} is not a valid Windows registry hive (missing 'regf' header)")

    patched = 0
    off = 0x1000
    while True:
        p = data.find(b"vk", off)
        if p < 0 or p + 27 > len(data):
            break
        name_len, data_len, data_off, val_type, flags, spare = struct.unpack_from("<HIIIHH", data, p + 2)
        if name_len == 7 and data[p + 20 : p + 27] == b"Element" and val_type == 3 and data_len >= 0x58:
            hbin_off = 0x1000 + data_off
            if hbin_off + 4 + data_len <= len(data):
                cell_size_signed = struct.unpack_from("<i", data, hbin_off)[0]
                if cell_size_signed < 0 and (-cell_size_signed) >= 4 + 0x58:
                    d_abs = hbin_off + 4
                    dev_type = struct.unpack_from("<I", data, d_abs + 0x10)[0]
                    part_raw = bytes(data[d_abs + 0x20 : d_abs + 0x30])
                    disk_raw = bytes(data[d_abs + 0x38 : d_abs + 0x48])
                    if dev_type == 6 and disk_raw == disk_guid.bytes_le and part_raw in allowed_parts:
                        pguid = allowed_parts[part_raw]
                        native = make_native_gpt_element(disk_guid, pguid)
                        old_len = data_len
                        # Shrink vk.DataLength in-place to 0x58, write native blob, zero remainder
                        struct.pack_into("<I", data, p + 4, len(native))
                        data[d_abs : d_abs + len(native)] = native
                        if old_len > len(native):
                            data[d_abs + len(native) : d_abs + old_len] = b"\x00" * (old_len - len(native))
                        patched += 1
                        print(
                            f"  Patched vk@{p:#x}: data_len {old_len:#x} -> {len(native):#x} "
                            f"(PART={str(pguid).upper()} DISK={str(disk_guid).upper()})"
                        )
        off = p + 1

    if patched < 3:
        raise RuntimeError(f"Expected to patch at least 3 GPT device elements (bootmgr + device + osdevice), patched {patched}")

    # Recompute regf header checksum at 0x1FC
    csum = regf_checksum(data)
    struct.pack_into("<I", data, 0x1FC, csum)

    with open(dst_path, "wb") as f:
        f.write(data)
    print(f"Wrote {dst_path} ({len(data)} bytes, {patched} elements converted, regf csum={csum:#010x})")


def verify_bcd(path: str, disk_guid_s: str, esp_guid_s: str, win_guid_s: str, require_system_store: bool = False) -> None:
    data = open(path, "rb").read()
    assert data[:4] == b"regf", "Missing regf signature"
    stored_csum = struct.unpack_from("<I", data, 0x1FC)[0]
    calc_csum = regf_checksum(data)
    assert stored_csum == calc_csum, f"regf checksum mismatch: {stored_csum:#x} != {calc_csum:#x}"
    assert b"j\x006\x00p\x00l\x00u\x00s\x00" not in data, "VHD filename still present in BCD!"
    assert b"v\x00h\x00d\x00" not in data.lower(), "VHD extension still present in BCD!"

    if require_system_store:
        assert "BCD00000000".encode("utf-16le") in data, "Missing Description\\KeyName=BCD00000000!"
        assert b"System" in data, "Missing Description\\System!"
        assert b"TreatAsSystem" in data, "Missing Description\\TreatAsSystem!"

    dg = uuid.UUID(disk_guid_s).bytes_le
    eg = uuid.UUID(esp_guid_s).bytes_le
    wg = uuid.UUID(win_guid_s).bytes_le
    dc, ec, wc = data.count(dg), data.count(eg), data.count(wg)
    ss_tag = " | SYS_STORE=OK" if require_system_store else ""
    print(f"VERIFY OK: regf_csum={calc_csum:#010x} | DISK={dc}x ESP={ec}x WIN={wc}x | VHD_PATH=0x{ss_tag}")
    assert dc == ec + wc and ec >= 1 and wc >= 2, f"Unexpected GUID counts: disk={dc} esp={ec} win={wc}"


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--require-system-store", action="store_true", help="Verify BCD00000000 + System + TreatAsSystem keys exist.")
    ap.add_argument("src")
    ap.add_argument("dst")
    ap.add_argument("disk_guid")
    ap.add_argument("esp_guid")
    ap.add_argument("win_guid")
    args = ap.parse_args()
    patch_bcd_file(args.src, args.dst, args.disk_guid, args.esp_guid, args.win_guid)
    verify_bcd(args.dst, args.disk_guid, args.esp_guid, args.win_guid, args.require_system_store)
    return 0


if __name__ == "__main__":
    sys.exit(main())
