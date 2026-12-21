#!/usr/bin/env python3
"""
Patch GPT DiskGUID and ESP/Windows Partition GUIDs in BOTH primary & backup GPT
headers/tables of a fixed VHD (or raw disk image), recomputing both CRCs.

Also supports --dump-offsets <vhd_path> to print exact ESP/WIN LBA ranges so
raw slices can be extracted and streamed directly to mmcblk0p54 / mmcblk0p55.
"""

import argparse
import struct
import sys
import uuid
import zlib

SECTOR_SIZE = 512
GPT_SIGNATURE = b"EFI PART"

ESP_TYPE_GUID = uuid.UUID("C12A7328-F81F-11D2-BA4B-00A0C93EC93B")
WIN_TYPE_GUID = uuid.UUID("EBD0A0A2-B9E5-4433-87C0-68B6B72699C7")


def crc32(data: bytes) -> int:
    return zlib.crc32(data) & 0xFFFFFFFF


def parse_header(buf: bytes) -> dict:
    if len(buf) < 92 or buf[0:8] != GPT_SIGNATURE:
        raise ValueError("Invalid GPT header signature (expected 'EFI PART')")
    (
        sig,
        rev,
        hdr_size,
        hdr_crc,
        reserved,
        cur_lba,
        bak_lba,
        first_usable,
        last_usable,
        disk_guid_raw,
        part_entry_lba,
        num_entries,
        entry_size,
        entries_crc,
    ) = struct.unpack_from("<8sIIIIQQQQ16sQIII", buf, 0)
    return {
        "sig": sig,
        "rev": rev,
        "hdr_size": hdr_size,
        "hdr_crc": hdr_crc,
        "reserved": reserved,
        "cur_lba": cur_lba,
        "bak_lba": bak_lba,
        "first_usable": first_usable,
        "last_usable": last_usable,
        "disk_guid": uuid.UUID(bytes_le=disk_guid_raw),
        "part_entry_lba": part_entry_lba,
        "num_entries": num_entries,
        "entry_size": entry_size,
        "entries_crc": entries_crc,
    }


def read_entries(fh, hdr: dict) -> bytearray:
    fh.seek(hdr["part_entry_lba"] * SECTOR_SIZE)
    table_len = hdr["num_entries"] * hdr["entry_size"]
    return bytearray(fh.read(table_len))


def find_partitions(entries: bytes, hdr: dict):
    esp_idx = None
    win_idx = None
    info = {}
    es = hdr["entry_size"]
    for i in range(hdr["num_entries"]):
        off = i * es
        type_raw = bytes(entries[off : off + 16])
        if type_raw == b"\x00" * 16:
            continue
        tguid = uuid.UUID(bytes_le=type_raw)
        uguid = uuid.UUID(bytes_le=bytes(entries[off + 16 : off + 32]))
        first_lba, last_lba = struct.unpack_from("<QQ", entries, off + 32)
        if tguid == ESP_TYPE_GUID and esp_idx is None:
            esp_idx = i
            info["esp"] = (i, uguid, first_lba, last_lba)
        elif tguid == WIN_TYPE_GUID and win_idx is None:
            win_idx = i
            info["win"] = (i, uguid, first_lba, last_lba)
    return info


def dump_offsets(path: str) -> None:
    with open(path, "rb") as fh:
        fh.seek(1 * SECTOR_SIZE)
        hdr = parse_header(fh.read(SECTOR_SIZE))
        entries = read_entries(fh, hdr)
        info = find_partitions(entries, hdr)
        if "esp" not in info or "win" not in info:
            raise RuntimeError(f"Could not find both ESP and WIN partitions in {path}")
        _, esp_guid, esp_s, esp_e = info["esp"]
        _, win_guid, win_s, win_e = info["win"]
        print(f"DISK_GUID={str(hdr['disk_guid']).upper()}")
        print(f"ESP_GUID={str(esp_guid).upper()}")
        print(f"ESP_START_LBA={esp_s}")
        print(f"ESP_END_LBA={esp_e}")
        print(f"ESP_SECTORS={esp_e - esp_s + 1}")
        print(f"WIN_GUID={str(win_guid).upper()}")
        print(f"WIN_START_LBA={win_s}")
        print(f"WIN_END_LBA={win_e}")
        print(f"WIN_SECTORS={win_e - win_s + 1}")


def recompute_and_write_header(fh, hdr_lba: int, hdr_raw: bytearray, new_disk_guid: uuid.UUID, new_entries_crc: int, hdr_size: int) -> None:
    struct.pack_into("<16s", hdr_raw, 56, new_disk_guid.bytes_le)
    struct.pack_into("<I", hdr_raw, 88, new_entries_crc)
    struct.pack_into("<I", hdr_raw, 16, 0)
    new_hdr_crc = crc32(bytes(hdr_raw[:hdr_size]))
    struct.pack_into("<I", hdr_raw, 16, new_hdr_crc)
    fh.seek(hdr_lba * SECTOR_SIZE)
    fh.write(hdr_raw)


def patch_guids(path: str, disk_guid_s: str, esp_guid_s: str, win_guid_s: str) -> None:
    new_disk = uuid.UUID(disk_guid_s)
    new_esp = uuid.UUID(esp_guid_s)
    new_win = uuid.UUID(win_guid_s)

    with open(path, "r+b") as fh:
        # Primary header at LBA 1
        fh.seek(1 * SECTOR_SIZE)
        pri_raw = bytearray(fh.read(SECTOR_SIZE))
        pri = parse_header(pri_raw)

        # Backup header at BackupLBA (handles fixed VHD 512-byte footer safely!)
        bak_lba = pri["bak_lba"]
        fh.seek(bak_lba * SECTOR_SIZE)
        bak_raw = bytearray(fh.read(SECTOR_SIZE))
        bak = parse_header(bak_raw)

        if pri["num_entries"] != bak["num_entries"] or pri["entry_size"] != bak["entry_size"]:
            raise RuntimeError("Primary and Backup GPT entry layouts do not match!")

        for label, hdr_lba, hdr_raw, hdr in (
            ("primary", 1, pri_raw, pri),
            ("backup", bak_lba, bak_raw, bak),
        ):
            entries = read_entries(fh, hdr)
            info = find_partitions(entries, hdr)
            if "esp" not in info or "win" not in info:
                raise RuntimeError(f"Missing ESP or WIN partition in {label} GPT table")
            es = hdr["entry_size"]
            esp_idx, _, esp_s, esp_e = info["esp"]
            win_idx, _, win_s, win_e = info["win"]
            struct.pack_into("<16s", entries, esp_idx * es + 16, new_esp.bytes_le)
            struct.pack_into("<16s", entries, win_idx * es + 16, new_win.bytes_le)

            new_entries_crc = crc32(bytes(entries))
            fh.seek(hdr["part_entry_lba"] * SECTOR_SIZE)
            fh.write(entries)

            recompute_and_write_header(fh, hdr_lba, hdr_raw, new_disk, new_entries_crc, hdr["hdr_size"])
            if label == "primary":
                print(f"Patched primary+backup GPT:")
                print(f"  DISK_GUID -> {str(new_disk).upper()}")
                print(f"  ESP_GUID  -> {str(new_esp).upper()} (LBA {esp_s}..{esp_e}, {esp_e - esp_s + 1} sectors)")
                print(f"  WIN_GUID  -> {str(new_win).upper()} (LBA {win_s}..{win_e}, {win_e - win_s + 1} sectors)")


def verify_gpt(path: str) -> None:
    with open(path, "rb") as fh:
        fh.seek(1 * SECTOR_SIZE)
        pri_raw = fh.read(SECTOR_SIZE)
        pri = parse_header(pri_raw)
        bak_lba = pri["bak_lba"]
        fh.seek(bak_lba * SECTOR_SIZE)
        bak_raw = fh.read(SECTOR_SIZE)
        bak = parse_header(bak_raw)

        for label, raw, hdr in (("primary", pri_raw, pri), ("backup", bak_raw, bak)):
            tmp = bytearray(raw)
            struct.pack_into("<I", tmp, 16, 0)
            calc_hdr = crc32(bytes(tmp[: hdr["hdr_size"]]))
            if calc_hdr != hdr["hdr_crc"]:
                raise RuntimeError(f"{label} header CRC mismatch: {calc_hdr:#x} != {hdr['hdr_crc']:#x}")
            entries = read_entries(fh, hdr)
            calc_ent = crc32(bytes(entries))
            if calc_ent != hdr["entries_crc"]:
                raise RuntimeError(f"{label} entries CRC mismatch: {calc_ent:#x} != {hdr['entries_crc']:#x}")
        print(f"GPT CRC verification PASSED for both primary (LBA 1) and backup (LBA {bak_lba})")


def main() -> int:
    parser = argparse.ArgumentParser(description="Patch/inspect GPT GUIDs in a fixed VHD or raw image.")
    parser.add_argument("--dump-offsets", metavar="VHD", help="Print ESP/WIN LBA ranges and GUIDs.")
    parser.add_argument("--verify", metavar="VHD", help="Verify primary & backup GPT CRCs.")
    parser.add_argument("vhd", nargs="?", help="Path to VHD/raw image.")
    parser.add_argument("disk_guid", nargs="?", help="Target Disk GUID.")
    parser.add_argument("esp_guid", nargs="?", help="Target ESP Partition GUID.")
    parser.add_argument("win_guid", nargs="?", help="Target Windows Partition GUID.")
    args = parser.parse_args()

    if args.dump_offsets:
        dump_offsets(args.dump_offsets)
        return 0
    if args.verify:
        verify_gpt(args.verify)
        return 0
    if not (args.vhd and args.disk_guid and args.esp_guid and args.win_guid):
        parser.error("Usage: patch_vhd_guids.py <vhd_path> <disk_guid> <esp_guid> <win_guid>")
    patch_guids(args.vhd, args.disk_guid, args.esp_guid, args.win_guid)
    verify_gpt(args.vhd)
    return 0


if __name__ == "__main__":
    sys.exit(main())
