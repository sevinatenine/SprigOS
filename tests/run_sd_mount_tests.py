#!/usr/bin/env python3
"""Does an SD card the Sprig is handed actually mount? Builds the layouts real computers produce (MBR at the usual
offsets, GPT from macOS, a bare FAT32 volume, exFAT/NTFS cards, a blank card, small FAT32) and runs the real src/fs.c
on each, checking both the result and the reason text the Sprig shows.   python3 tests/run_sd_mount_tests.py"""
import os, struct, subprocess, sys, tempfile, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from run_fs_tests import build_fat32, check, BAD, HERE, run

def protective_mbr(total):
    m = bytearray(512); m[446 + 4] = 0xEE
    struct.pack_into("<II", m, 446 + 8, 1, min(total - 1, 0xFFFFFFFF)); m[510:512] = b"\x55\xAA"
    return m

def to_gpt(img, part_start, type_guid=bytes([0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7])):
    """Replace the MBR with a protective MBR + GPT whose single entry points at the FAT volume."""
    img = bytearray(img); total = len(img) // 512
    img[0:512] = protective_mbr(total)
    ent = bytearray(128); ent[0:16] = type_guid; ent[16:32] = bytes(range(1, 17))
    struct.pack_into("<QQQ", ent, 32, part_start, total - 34, 0); ent[56:56 + 14] = "Basic data".encode("utf-16le")[:14]
    table = bytearray(128 * 128); table[0:128] = ent
    h = bytearray(512); h[0:8] = b"EFI PART"; struct.pack_into("<IIIIQQQQ", h, 8, 0x10000, 92, 0, 0, 1, total - 1, 34, total - 34)
    h[56:72] = bytes(16); struct.pack_into("<QIII", h, 72, 2, 128, 128, zlib.crc32(bytes(table)))
    struct.pack_into("<I", h, 16, zlib.crc32(bytes(h[:92])))
    img[512:1024] = h; img[1024:1024 + len(table)] = table
    return img

def fake_vbs(oem):
    v = bytearray(512); v[0:3] = b"\xEB\x76\x90"; v[3:11] = oem; v[510:512] = b"\x55\xAA"; return v

def main():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "sd_mount_test")
        r = run(["gcc", "-O1", "-Wall", "-Wextra", "-I" + os.path.join(HERE, "mock"), "-I" + os.path.join(HERE, "..", "src"),
                 os.path.join(HERE, "sd_mount_test.c"), os.path.join(HERE, "..", "src", "fs.c"),
                 os.path.join(HERE, "mock", "mock_disk.c"), os.path.join(HERE, "mock", "mock_sd.c"), "-o", exe])
        if r.returncode: print(r.stderr); sys.exit("compile failed")
        if r.stderr.strip(): print(r.stderr)
        n = [0]
        def mount(img):
            n[0] += 1; p = os.path.join(td, f"c{n[0]}.img"); open(p, "wb").write(img)
            r = run([exe, p])
            if r.returncode: print(r.stdout, r.stderr); sys.exit("mount test crashed")
            return dict(l.split("|", 1) for l in r.stdout.splitlines())

        base, _, _ = build_fat32(part_start=2048)
        print("== layouts that must mount ==")
        for ps in (63, 2048, 8192):
            img, _, _ = build_fat32(part_start=ps)
            kv = mount(img); check(kv["ATTACH"] == "1" and kv["NFILES"] == "3", f"MBR, FAT32 partition starting at sector {ps}")
        kv = mount(to_gpt(base, 2048)); check(kv["ATTACH"] == "1" and kv["NFILES"] == "3", f"GPT (macOS Disk Utility default) + FAT32: {kv}")
        kv = mount(bytes(base[2048 * 512:])); check(kv["ATTACH"] == "1" and kv["NFILES"] == "3", "bare FAT32 volume, no partition table (superfloppy)")
        img, _, _ = build_fat32(total_secs=60000, spc=1, part_start=2048, strict=False)
        kv = mount(img); check(kv["ATTACH"] == "1", f"FAT32 with fewer than 65525 clusters (BPB says FAT32): {kv}")
        mb = bytearray(base); mb[446 + 4] = 0x0B
        kv = mount(mb); check(kv["ATTACH"] == "1", "MBR partition type 0x0B (FAT32 CHS)")

        print("\n== cards that cannot mount must say why ==")
        kv = mount(bytes(len(base))); check(kv["ATTACH"] == "0" and kv["WHY"] == "NO FAT SIGNATURE", f"blank card -> {kv['WHY']}")
        ex = bytearray(base); ex[446 + 4] = 0x07; ex[2048 * 512:2049 * 512] = fake_vbs(b"EXFAT   ")
        kv = mount(ex); check(kv["ATTACH"] == "0" and kv["WHY"] == "EXFAT: USE FAT32", f"exFAT in MBR -> {kv['WHY']}")
        nt = bytearray(base); nt[446 + 4] = 0x07; nt[2048 * 512:2049 * 512] = fake_vbs(b"NTFS    ")
        kv = mount(nt); check(kv["ATTACH"] == "0" and kv["WHY"] == "NTFS: USE FAT32", f"NTFS in MBR -> {kv['WHY']}")
        g = to_gpt(base, 2048); g[2048 * 512:2049 * 512] = fake_vbs(b"EXFAT   ")
        kv = mount(g); check(kv["ATTACH"] == "0" and kv["WHY"] == "EXFAT: USE FAT32", f"exFAT in GPT -> {kv['WHY']}")
        g = to_gpt(base, 2048); g[1024:1040] = bytes(16)
        kv = mount(g); check(kv["ATTACH"] == "0" and kv["WHY"] == "GPT: NO FAT PARTITION", f"GPT without a data partition -> {kv['WHY']}")
        ex = bytearray(base[2048 * 512:]); ex[0:11] = b"\xEB\x76\x90EXFAT   "; ex[11:64] = bytes(53)
        kv = mount(ex); check(kv["ATTACH"] == "0" and kv["WHY"] == "EXFAT: USE FAT32", f"bare exFAT volume -> {kv['WHY']}")
        sm = bytearray(base); struct.pack_into("<I", sm, 2048 * 512 + 32, 10_000_000)
        kv = mount(sm); check(kv["ATTACH"] == "0" and kv["WHY"] == "VOLUME BIGGER THAN CARD", f"volume bigger than the card -> {kv['WHY']}")
    print("\nALL PASSED" if not BAD else "\nFAILED: %d" % len(BAD)); sys.exit(1 if BAD else 0)

if __name__ == "__main__": main()
