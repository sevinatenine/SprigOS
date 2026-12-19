#!/usr/bin/env python3
"""Tests the on-device FAT driver (src/fs.c) on a PC.

Builds FAT12 volumes the way Windows/macOS/Linux write them (long file names, sub-folders, hidden and dot
files, deleted entries, fragmented files, chains that cross a FAT sector boundary), runs the real fs.c against
them through a RAM-backed disk, then checks the result with an independent Python FAT reader: delete,
free-space bookkeeping, blank-flash detection and the volume fs_mkfs() creates.
Needs gcc.   python3 tests/run_fs_tests.py"""
import os, random, struct, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOTAL = 2560                      # sectors in the Sprig drive (1.25 MB)
BAD = []

def check(cond, msg):
    print(("  ok   " if cond else "  FAIL ") + msg)
    if not cond: BAD.append(msg)

def lfn_checksum(short11):
    s = 0
    for c in short11: s = (((s & 1) << 7) + (s >> 1) + c) & 0xFF
    return s

def short_entry(name8, ext3, attr, cluster, size, nt=0):
    e = bytearray(32)
    e[0:11] = name8.ljust(8).encode()[:8] + ext3.ljust(3).encode()[:3]
    e[11] = attr; e[12] = nt
    struct.pack_into("<H", e, 26, cluster); struct.pack_into("<I", e, 28, size)
    return bytes(e)

def lfn_entries(long_name, short11):
    ck = lfn_checksum(short11)
    u = [ord(c) for c in long_name] + [0]
    u += [0xFFFF] * ((-len(u)) % 13)
    parts = [u[i:i + 13] for i in range(0, len(u), 13)]
    out = []
    for n, p in reversed(list(enumerate(parts, 1))):
        e = bytearray(32)
        e[0] = n | (0x40 if n == len(parts) else 0); e[11] = 0x0F; e[13] = ck
        for i, off in enumerate([1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30]):
            struct.pack_into("<H", e, off, p[i])
        out.append(bytes(e))
    return out

class Img:
    def __init__(self, spc):
        self.spc = spc; self.root_ent = 128
        root_secs = self.root_ent * 32 // 512
        fsz = 1
        for _ in range(5):
            clusters = (TOTAL - 1 - 2 * fsz - root_secs) // spc
            fsz = (((clusters + 2) * 3 + 1) // 2 + 511) // 512
        self.fsz, self.root_secs, self.clusters = fsz, root_secs, clusters
        self.data_start = 1 + 2 * fsz + root_secs
        self.b = bytearray(b"\xFF" * (TOTAL * 512))
        for i in range(1, self.data_start): self.b[i * 512:(i + 1) * 512] = bytes(512)
        self.fat = {}; self.next_free = 2; self.holes = []

    def boot(self):
        s = bytearray(512)
        s[0:3] = b"\xEB\x3C\x90"; s[3:11] = b"MSDOS5.0"
        struct.pack_into("<HBHBHHBH", s, 11, 512, self.spc, 1, 2, self.root_ent, TOTAL, 0xF8, self.fsz)
        s[38] = 0x29; s[43:54] = b"SPRIG DRIVE"; s[54:62] = b"FAT12   "; s[510:512] = b"\x55\xAA"
        self.b[0:512] = s

    def alloc(self, n, scatter=False):
        if scatter:
            cl = [self.next_free + 2 * i for i in range(n)]; self.next_free += 2 * n
            self.holes += [c + 1 for c in cl]
        else:
            cl = list(range(self.next_free, self.next_free + n)); self.next_free += n
        return cl

    def chain(self, cl):
        for a, b in zip(cl, cl[1:]): self.fat[a] = b
        self.fat[cl[-1]] = 0xFFF

    def put(self, cl, data):
        cb = self.spc * 512
        for i, c in enumerate(cl):
            lba = self.data_start + (c - 2) * self.spc
            self.b[lba * 512:(lba + self.spc) * 512] = data[i * cb:(i + 1) * cb].ljust(cb, b"\0")

    def file(self, size, seed, scatter=False, clusters=None):
        data = random.Random(seed).randbytes(size)
        cl = clusters or self.alloc(max(1, -(-size // (self.spc * 512))), scatter)
        self.chain(cl); self.put(cl, data)
        return cl[0], data

    def write_fat(self):
        fat = bytearray(self.fsz * 512)
        fat[0:3] = b"\xF8\xFF\xFF"
        for c, v in self.fat.items():
            off = c + c // 2
            if c & 1: fat[off] = (fat[off] & 0x0F) | ((v & 0xF) << 4); fat[off + 1] = v >> 4
            else: fat[off] = v & 0xFF; fat[off + 1] = (fat[off + 1] & 0xF0) | (v >> 8)
        for k in range(2):
            o = (1 + k * self.fsz) * 512; self.b[o:o + len(fat)] = fat

    def write_dir(self, entries, where):
        raw = b"".join(entries)
        if where is None:
            o = (1 + 2 * self.fsz) * 512; assert len(raw) <= self.root_secs * 512; self.b[o:o + len(raw)] = raw
        else: self.put(where, raw)

def short_of(long_name):
    base, _, ext = long_name.upper().rpartition(".")
    return base.replace(" ", "")[:6] + "~1", ext[:3]

def build(spc):
    im = Img(spc); im.boot(); exp = {}
    root, sub = [], []
    def add(lst, long_name, attr, cl, size, short=None, nt=0):
        s8, s3 = short or short_of(long_name)
        se = short_entry(s8, s3, attr, cl, size, nt)
        if long_name and not short: lst += lfn_entries(long_name, se[:11])
        lst.append(se)

    root.append(short_entry("SPRIG DRI", "VE", 0x08, 0, 0))                       # volume label
    d = bytearray(short_entry("OLDSTUFF", "SMF", 0x20, 0, 0)); d[0] = 0xE5; root.append(bytes(d))  # deleted
    c, data = im.file(5000, 1); add(root, "SONG.SMF", 0x20, c, 5000, ("SONG", "SMF")); exp["/SONG.SMF"] = (5000, data, True)
    c, data = im.file(20000, 2); add(root, "My Long Video Name.smf", 0x20, c, 20000); exp["/My Long Video Name.smf"] = (20000, data, True)
    if spc == 1:   # contiguous chain that crosses the FAT12 sector boundary
        c, data = im.file(358400, 3); add(root, "Big Album.smf", 0x20, c, len(data)); exp["/Big Album.smf"] = (len(data), data, True)
    c, data = im.file(6 * spc * 512, 4, scatter=True); add(root, "Fragmented Clip.smf", 0x20, c, len(data)); exp["/Fragmented Clip.smf"] = (len(data), data, False)
    c, data = im.file(100, 5); add(root, "", 0x22, c, 100, ("SECRET", "TXT"))              # hidden
    c, data = im.file(100, 6); add(root, "._Mac Junk.smf", 0x20, c, 100)                     # dot file
    c, data = im.file(100, 7); add(root, "", 0x20, c, 100, (".FSEVEN", ""))                  # dot file, short only
    dc = im.alloc(1); im.chain(dc)
    c1, d1 = im.file(3000, 8); c2, d2 = im.file(700, 9)
    sub += [short_entry(".", "", 0x10, dc[0], 0), short_entry("..", "", 0x10, 0, 0)]
    add(sub, "Track 01 - Intro.smf", 0x20, c1, 3000)
    add(sub, "", 0x20, c2, 700, ("A", "JS"), nt=0x18)
    im.write_dir(sub, dc)
    add(root, "Music", 0x10, dc[0], 0)
    exp["/Music/Track 01 - Intro.smf"] = (3000, d1, True); exp["/Music/A.JS"] = (700, d2, True)
    if im.holes:
        hc = im.holes[:4]; c, data = im.file(4 * spc * 512, 10, clusters=hc); add(root, "Interleave.bin", 0x20, c, len(data)); exp["/Interleave.bin"] = (len(data), data, False)
    im.write_dir(root, None); im.write_fat()
    return im, exp

class Vol:
    def __init__(self, b):
        self.b = b
        (bps, self.spc, res, nf, rootent, tot, _, fsz) = struct.unpack_from("<HBHBHHBH", b, 11)
        assert bps == 512 and b[510:512] == b"\x55\xAA"
        self.res, self.nf, self.fsz = res, nf, fsz
        self.root_lba = res + nf * fsz; self.root_secs = rootent * 32 // 512
        self.data = self.root_lba + self.root_secs; self.clusters = (tot - self.data) // self.spc
    def fat(self, c):
        base = self.res * 512; off = c + c // 2
        x = self.b[base + off] | (self.b[base + off + 1] << 8)
        return x >> 4 if c & 1 else x & 0xFFF
    def free(self): return sum(1 for c in range(2, self.clusters + 2) if self.fat(c) == 0)
    def fats_equal(self): return self.b[self.res * 512:(self.res + self.fsz) * 512] == self.b[(self.res + self.fsz) * 512:(self.res + 2 * self.fsz) * 512]
    def read_dir(self, cluster):
        if cluster == 0: raw = bytes(self.b[self.root_lba * 512:(self.root_lba + self.root_secs) * 512])
        else:
            raw = b""; c = cluster
            while 2 <= c < 0xFF8:
                lba = self.data + (c - 2) * self.spc; raw += bytes(self.b[lba * 512:(lba + self.spc) * 512]); c = self.fat(c)
        out, lfn = [], []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0: break
            if e[0] == 0xE5: lfn = []; continue
            if e[11] == 0x0F: lfn.append(e); continue
            if lfn:
                chars = []
                for l in reversed(lfn):
                    for off in [1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30]:
                        ch = struct.unpack_from("<H", l, off)[0]
                        if ch in (0, 0xFFFF): break
                        chars.append(chr(ch))
                name = "".join(chars)
            else:
                name = e[0:8].decode().rstrip() + ("." + e[8:11].decode().rstrip() if e[8:11].strip() else "")
            lfn = []
            out.append((name, e[11], struct.unpack_from("<H", e, 26)[0], struct.unpack_from("<I", e, 28)[0]))
        return out

def build_fat32(total_secs=200000, spc=2, part_start=2048, strict=True):
    """MBR + one FAT32 partition with a long-named file, a subfolder, a fragmented file, hidden file."""
    part = total_secs - part_start
    res, nf = 32, 2
    fsz = 1
    for _ in range(6):
        clusters = (part - res - nf * fsz) // spc
        fsz = ((clusters + 2) * 4 + 511) // 512
    clusters = (part - res - nf * fsz) // spc
    assert clusters >= 65525 or not strict, clusters
    b = bytearray(total_secs * 512)
    mbr = bytearray(512); mbr[446 + 4] = 0x0C
    struct.pack_into("<II", mbr, 446 + 8, part_start, part); mbr[510:512] = b"\x55\xAA"
    b[0:512] = mbr
    base = part_start * 512
    bs = bytearray(512); bs[0:3] = b"\xEB\x58\x90"; bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<HBHBHHBHHHII", bs, 11, 512, spc, res, nf, 0, 0, 0xF8, 0, 63, 255, part_start, part)
    struct.pack_into("<IHHI", bs, 36, fsz, 0, 0, 2)       # fat size, flags, version, root cluster
    struct.pack_into("<HH", bs, 48, 1, 6)                  # FSInfo sector, backup boot
    bs[66] = 0x29; bs[71:82] = b"SDTEST     "; bs[82:90] = b"FAT32   "; bs[510:512] = b"\x55\xAA"
    b[base:base + 512] = bs
    fat = {0: 0x0FFFFFF8, 1: 0x0FFFFFFF}
    nxt = [3]  # cluster 2 = root dir
    fat[2] = 0x0FFFFFFF
    def data_off(c): return base + (res + nf * fsz + (c - 2) * spc) * 512
    cb = spc * 512
    def alloc(n, frag=False):
        if frag: cl = [nxt[0] + 2 * i for i in range(n)]; nxt[0] += 2 * n + 1
        else: cl = list(range(nxt[0], nxt[0] + n)); nxt[0] += n
        for a, c in zip(cl, cl[1:]): fat[a] = c
        fat[cl[-1]] = 0x0FFFFFFF
        return cl
    def put(cl, data):
        for i, c in enumerate(cl): b[data_off(c):data_off(c) + cb] = data[i * cb:(i + 1) * cb].ljust(cb, b"\0")
    def entry(n8, e3, attr, cl, size):
        e = bytearray(32); e[0:11] = n8.ljust(8).encode()[:8] + e3.ljust(3).encode()[:3]; e[11] = attr
        struct.pack_into("<H", e, 20, cl >> 16); struct.pack_into("<H", e, 26, cl & 0xFFFF); struct.pack_into("<I", e, 28, size)
        return bytes(e)
    def add(lst, long_name, n8, e3, attr, cl, size):
        se = entry(n8, e3, attr, cl, size)
        if long_name: lst += lfn_entries(long_name, se[:11])
        lst.append(se)
    root, sub, exp = [], [], {}
    d1 = random.Random(1).randbytes(300000); c1 = alloc(-(-len(d1) // cb)); put(c1, d1)
    add(root, "Big Track.smf", "BIGTRA~1", "SMF", 0x20, c1[0], len(d1)); exp["/Big Track.smf"] = d1
    d2 = random.Random(2).randbytes(70000); c2 = alloc(-(-len(d2) // cb), frag=True); put(c2, d2)
    add(root, "Fragmented clip.smf", "FRAGME~1", "SMF", 0x20, c2[0], len(d2)); exp["/Fragmented clip.smf"] = d2
    d3 = random.Random(3).randbytes(100); c3 = alloc(1); put(c3, d3)
    add(root, "", "HIDDEN", "TXT", 0x22, c3[0], 100)
    dc = alloc(1)
    d4 = random.Random(4).randbytes(5000); c4 = alloc(-(-len(d4) // cb)); put(c4, d4)
    sub += [entry(".", "", 0x10, dc[0], 0), entry("..", "", 0x10, 0, 0)]
    add(sub, "game one.js", "GAMEON~1", "JS", 0x20, c4[0], len(d4)); exp["/Games/game one.js"] = d4
    put(dc, b"".join(sub)); add(root, "Games", "GAMES", "", 0x10, dc[0], 0)
    put([2], b"".join(root))
    for k in range(nf):
        o = base + (res + k * fsz) * 512
        for c, v in fat.items(): struct.pack_into("<I", b, o + c * 4, v)
    free_c = clusters - len([c for c in fat if c >= 2])
    fi = bytearray(512); struct.pack_into("<I", fi, 0, 0x41615252); struct.pack_into("<I", fi, 484, 0x61417272)
    struct.pack_into("<II", fi, 488, free_c, 3); fi[510:512] = b"\x55\xAA"
    b[base + 512:base + 1024] = fi
    return b, exp, free_c * cb // 1024

def run(cmd): return subprocess.run(cmd, capture_output=True, text=True)

def main():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "fs_test")
        r = run(["gcc", "-O1", "-Wall", "-Wextra", "-I" + os.path.join(HERE, "mock"), "-I" + os.path.join(HERE, "..", "src"),
                 os.path.join(HERE, "fs_test.c"), os.path.join(HERE, "..", "src", "fs.c"), os.path.join(HERE, "mock", "mock_disk.c"), os.path.join(HERE, "mock", "mock_sd.c"), "-o", exe])
        if r.returncode: print(r.stderr); sys.exit("compile failed")
        if r.stderr.strip(): print(r.stderr)
        # ---- SD card: MBR + FAT32 ----
        print("\n== SD card: MBR + FAT32 ==")
        exe2 = os.path.join(td, "sd_fs_test")
        r = run(["gcc", "-O1", "-Wall", "-Wextra", "-I" + os.path.join(HERE, "mock"), "-I" + os.path.join(HERE, "..", "src"),
                 os.path.join(HERE, "sd_fs_test.c"), os.path.join(HERE, "..", "src", "fs.c"), os.path.join(HERE, "mock", "mock_disk.c"),
                 os.path.join(HERE, "mock", "mock_sd.c"), "-o", exe2])
        if r.returncode: print(r.stderr); sys.exit("sd test compile failed")
        img, expd, free_kb = build_fat32()
        sdimg = os.path.join(td, "sd.img"); open(sdimg, "wb").write(img)
        sdout = os.path.join(td, "sd_out.img")
        r = run([exe2, sdimg, sdout])
        if r.returncode: print(r.stdout, r.stderr); sys.exit("sd_fs_test crashed")
        kv = {}; ents = {}; sums = {}; rnd = {}
        for line in r.stdout.splitlines():
            p = line.split("|")
            if p[0] == "E": ents[p[1]] = p
            elif p[0] == "S": sums[p[1]] = p
            elif p[0] == "R": rnd[p[1]] = p
            else: kv[p[0]] = p[1]
        def h31(d):
            x = 0
            for c in d: x = (x * 31 + c) & 0xFFFFFFFF
            return x
        check(kv.get("ATTACH") == "1" and kv.get("READY") == "1", "SD: MBR partition found, FAT32 volume mounts")
        check(sorted(ents) == ["/Big Track.smf", "/Fragmented clip.smf", "/Games", "/Games/game one.js"], f"SD: listing (long names, subfolder, hidden skipped): {sorted(ents)}")
        check(all(p[4] == "dev=1" for p in ents.values()), "SD: entries are tagged as SD")
        for path, d in expd.items():
            s = sums.get(path)
            check(bool(s) and int(s[2]) == len(d) and int(s[3]) == h31(d), f"SD: {path} reads back byte-exact ({len(d)} bytes, 300-byte reads)")
            check(bool(s) and s[4] == "mapped=0", f"SD: {path} is not XIP-mappable")
            mid = len(d) // 2; g = d[mid:mid + 7]
            check(path in rnd and int(rnd[path][3]) == h31(g), f"SD: {path} random-access read at {mid}")
        check(int(kv.get("FREE", "0")) == free_kb, f"SD: free space from FSInfo = {free_kb} KB (got {kv.get('FREE')})")
        check(kv.get("DEL") == "1" and kv.get("FIND_AFTER") == "0", "SD: delete a FAT32 file")
        check(int(kv["FREE_AFTER"]) == free_kb, "SD: FSInfo is left alone by delete (free count is only a hint)")
        out = open(sdout, "rb").read()
        base = 2048 * 512
        fsz = struct.unpack_from("<I", out, base + 36)[0]
        def chain_free(o, c): return struct.unpack_from("<I", out, o + c * 4)[0] & 0x0FFFFFFF == 0
        f1 = base + 32 * 512; f2 = f1 + fsz * 512
        check(all(chain_free(f1, c) for c in range(3, 3 + -(-300000 // 1024))) and out[f1:f1 + fsz * 512] == out[f2:f2 + fsz * 512],
              "SD: deleted file's clusters are free in both FAT copies")
        check(struct.unpack_from("<I", out, f1 + 2 * 4)[0] & 0x0FFFFFFF == 0x0FFFFFFF, "SD: root cluster still allocated")

        for spc in (1, 2, 4):
            print(f"\n== volume with {spc} sector(s) per cluster ==")
            im, exp = build(spc)
            src = os.path.join(td, f"v{spc}.img"); open(src, "wb").write(im.b)
            victim = "/Music/Track 01 - Intro.smf"
            out1, out2 = os.path.join(td, f"d{spc}.img"), os.path.join(td, f"m{spc}.img")
            r = run([exe, src, out1, victim, out2])
            if r.returncode: print(r.stdout, r.stderr); sys.exit("fs_test crashed")
            kv = {}; E = {}; S = {}
            for line in r.stdout.splitlines():
                p = line.split("|")
                if p[0] == "E": E[p[1]] = (int(p[3]), int(p[4]), p[2])
                elif p[0] == "S": S[p[1]] = p[2:]
                else: kv[p[0]] = p[1]
            check(kv["MOUNT"] == "1" and kv["READY"] == "1", "mounts the volume")
            want = set(exp) | {"/Music"}
            check(set(E) == want, f"lists exactly the visible entries ({len(E)}): hidden/dot/deleted/label are skipped"
                  + ("" if set(E) == want else f"  diff {sorted(set(E) ^ want)}"))
            check(E.get("/Music", (0, 0))[1] == 1, "folder is reported as a folder")
            check(E.get("/Music/A.JS", (0, 0, ""))[2] == "JS" and E.get("/My Long Video Name.smf", (0, 0, ""))[2] == "SMF", "extensions parsed (long names too)")
            for path, (size, data, contiguous) in exp.items():
                s = S.get(path)
                if not s: check(False, f"{path} has a read record"); continue
                ssum = 0
                for byte in data: ssum = (ssum * 31 + byte) & 0xFFFFFFFF
                check(int(s[0]) == size and int(s[1]) == ssum, f"read {path} byte-exact in 37-byte chunks ({size} bytes)")
                mapped = s[2] == "mapped=1"
                check(mapped == contiguous and (not mapped or s[3] == "mapmatch=1"),
                      f"fs_map({path}) " + ("gives the right bytes" if contiguous else "refuses (fragmented)"))
            check(kv["FIND"] == "1" and kv["FINDNO"] == "0", "case-insensitive find works")
            v0 = Vol(bytearray(open(src, "rb").read())); v1 = Vol(bytearray(open(out1, "rb").read()))
            check(kv["DELFIND"] == "1" and kv["DELETE"] == "1" and kv["FIND_AFTER"] == "0", "deletes a file inside a folder (long-name entries + chain)")
            check(kv["DELDIR_NONEMPTY"] == "0", "refuses to delete a non-empty folder")
            sub_cl = [c for n, a, c, s_ in v1.read_dir(0) if n == "Music"][0]
            subnames = [n for n, *_ in v1.read_dir(sub_cl)]
            check("Track 01 - Intro.smf" not in subnames and "A" in [n.split(".")[0] for n in subnames], "independent reader: file gone, neighbour untouched")
            freed = v1.free() - v0.free()
            check(freed == -(-3000 // (spc * 512)), f"independent reader: exactly the file's {freed} cluster(s) freed")
            check(v1.fats_equal(), "both FAT copies stay identical after the delete")
            check(int(kv["FREE_AFTER"]) - int(kv["FREE"]) == freed * spc * 512, "fs_free_bytes() agrees")
            vm = Vol(bytearray(open(out2, "rb").read()))
            check(kv["BLANK"] == "1" and kv["MOUNT_BLANK"] == "0" and kv["READY_BLANK"] == "0", "erased flash counts as blank and does not mount")
            check(kv["MKFS"] == "1" and vm.read_dir(0) == [] and kv["MKFS_LIST"] == "0", "fs_mkfs() makes an empty volume the independent reader accepts")
            check(vm.free() == vm.clusters and vm.fats_equal() and int(kv["MKFS_FREE"]) == vm.clusters * vm.spc * 512, f"mkfs: all {vm.clusters} clusters free, FAT copies match")
            check(vm.fsz * 512 * 2 // 3 >= vm.clusters + 2 and vm.clusters < 4085, "mkfs: FAT big enough and cluster count in FAT12 range")
    print("\n" + ("ALL PASSED" if not BAD else f"{len(BAD)} FAILED"))
    sys.exit(1 if BAD else 0)

if __name__ == "__main__":
    main()
