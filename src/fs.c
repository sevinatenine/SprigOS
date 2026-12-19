#include "fs.h"
#include "flashdisk.h"
#include "sd.h"
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"

#define EOC 0xFFFFFFFFu

/* One FAT volume per device (flash drive, SD card). Supports FAT12/16/32, with an MBR partition table in
 * front (SD cards). `V` is the volume selected by fs_use(); entries remember which device they came from. */
typedef struct {
  bool ok, fat16, fat32;
  uint32_t base;                /* first sector of the volume on the device (MBR partition start) */
  uint32_t spc, fat_start, nfats, fat_secs, root_start, root_secs, root_ent, root_clus, info_sec;
  uint32_t data_start, clusters, cbytes, gen_seen;
} Vol;
static Vol vols[2];
static Vol *vp = &vols[DEV_FLASH];
static int cur_dev = DEV_FLASH;
#define V (*vp)

void fs_use(int dev) { cur_dev = dev == DEV_SD ? DEV_SD : DEV_FLASH; vp = &vols[cur_dev]; }
int fs_dev(void) { return cur_dev; }

/* ---- device access: every sector number below is relative to the volume start ---- */
static bool dev_ok(void) { return cur_dev == DEV_SD ? sd_present() : disk_ok(); }
static uint32_t dev_sectors(void) { return cur_dev == DEV_SD ? sd_sectors() : FS_SECTORS; }
static uint32_t dev_gen(void) { return cur_dev == DEV_SD ? sd_gen() : disk_gen(); }
static void dev_flush(void) { if (cur_dev == DEV_SD) sd_flush(); else disk_flush(); }
static const uint8_t *abs_view(uint32_t lba) { return cur_dev == DEV_SD ? sd_view(lba) : disk_view(lba); }
static const uint8_t *sec(uint32_t lba) { return abs_view(V.base + lba); }
static void sec_copy(uint32_t lba, uint8_t *dst) { memcpy(dst, sec(lba), 512); }
static bool sec_put(uint32_t lba, const uint8_t *src) { lba += V.base; return cur_dev == DEV_SD ? sd_write(lba, src) : disk_write(lba, src); }
uint32_t fs_gen(void) { return dev_gen(); }
bool fs_dev_ok(void) { return dev_ok(); }
#define NRC 4
static struct { int dev; uint32_t first, idx, c, used; } rcache[NRC]; /* fs_read cursors: avoid re-walking the cluster chain */
static uint32_t rc_tick;
static void rc_clear(void) { for (int i = 0; i < NRC; i++) rcache[i].first = 0; }

static inline uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static inline void wr16(uint8_t *p, uint32_t x) { p[0] = x; p[1] = x >> 8; }
static inline void wr32(uint8_t *p, uint32_t x) { p[0] = x; p[1] = x >> 8; p[2] = x >> 16; p[3] = x >> 24; }

static void resync(void);
bool fs_ready(void) { resync(); return V.ok; }

/* true when sector 0 has no boot signature at all (fresh/erased flash or the old media pack), so it is
 * safe to format. A volume we just can't read (exFAT, FAT32...) still has the signature and is left alone. */
bool fs_blank(void) { /* flash drive only */
  if (!disk_ok()) return false;
  const uint8_t *b = disk_view(0);
  return !(b[510] == 0x55 && b[511] == 0xAA);
}

static bool bpb_ok(const uint8_t *b) {
  return rd16(b + 11) == 512 && b[13] && !(b[13] & (b[13] - 1)) && b[16] && rd16(b + 14);
}

static const char *why = "";
const char *fs_why(void) { return why; }

/* Says what a volume boot sector that is not FAT actually is, so the screen can tell the user. */
static void why_not_fat(const uint8_t *b) {
  if (!memcmp(b + 3, "EXFAT   ", 8)) why = "EXFAT: USE FAT32";
  else if (!memcmp(b + 3, "NTFS    ", 8)) why = "NTFS: USE FAT32";
  else why = "NOT A FAT VOLUME";
}

/* GPT disk (the macOS Disk Utility default, and any card over 2 TB): first "basic data" partition that holds a FAT
 * volume. Returns its first sector, 0 if there is none (and sets `why`). */
static uint32_t gpt_find(void) {
  static const uint8_t basic[16] = {0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7};
  static uint8_t hdr[512], vbs[512];
  memcpy(hdr, abs_view(1), 512);
  if (memcmp(hdr, "EFI PART", 8)) { why = "BAD GPT HEADER"; return 0; }
  uint32_t lba = rd32(hdr + 72), n = rd32(hdr + 80), sz = rd32(hdr + 84);
  if (sz < 128 || sz > 512 || (sz & (sz - 1)) || n > 256) { why = "BAD GPT TABLE"; return 0; }
  why = "GPT: NO FAT PARTITION";
  for (uint32_t i = 0; i < n; i++) {
    const uint8_t *e = abs_view(lba + (i * sz) / 512) + (i * sz) % 512;
    if (memcmp(e, basic, 16)) continue;
    uint32_t start = rd32(e + 32);
    if (!start || start >= dev_sectors()) continue;
    memcpy(vbs, abs_view(start), 512);
    if (vbs[510] == 0x55 && vbs[511] == 0xAA && bpb_ok(vbs)) return start;
    why_not_fat(vbs);
  }
  return 0;
}

bool fs_mount(void) {
  static uint8_t bs[512];
  V.gen_seen = dev_gen();
  V.ok = false; V.base = 0;
  rc_clear();
  why = "";
  if (!dev_ok()) { why = "NO CARD"; return false; }
  uint32_t e0 = cur_dev == DEV_SD ? sd_errors() : 0;
  sec_copy(0, bs);
  if (cur_dev == DEV_SD && sd_errors() != e0) { why = "CARD READ ERRORS"; return false; } /* wiring / contact, not formatting */
  if (bs[510] != 0x55 || bs[511] != 0xAA) { why = "NO FAT SIGNATURE"; return false; }
  if (!bpb_ok(bs)) { /* not a bare volume: look for an MBR / GPT partition holding a FAT volume */
    if (!memcmp(bs + 3, "EXFAT   ", 8) || !memcmp(bs + 3, "NTFS    ", 8)) { why_not_fat(bs); return false; }
    uint32_t start = 0, t07 = 0; bool gpt = false, other = false;
    for (int i = 0; i < 4 && !start; i++) {
      const uint8_t *pe = bs + 446 + 16 * i;
      uint8_t t = pe[4];
      if (t == 0x01 || t == 0x04 || t == 0x06 || t == 0x0B || t == 0x0C || t == 0x0E || t == 0x1B || t == 0x1C || t == 0x1E) start = rd32(pe + 8);
      else if (t == 0xEE) gpt = true;
      else if (t == 0x07) { if (!t07) t07 = rd32(pe + 8); other = true; } /* exFAT / NTFS */
      else if (t) other = true;
    }
    if (!start && !gpt && t07 && t07 < dev_sectors()) { why_not_fat(abs_view(t07)); return false; }
    if (!start && gpt) { start = gpt_find(); if (!start) return false; }
    else if (!start) { why = other ? "NO FAT32 PARTITION" : "CARD NOT FORMATTED"; return false; }
    if (start >= dev_sectors()) { why = "BAD PARTITION START"; return false; }
    V.base = start;
    sec_copy(0, bs);
    if (bs[510] != 0x55 || bs[511] != 0xAA || !bpb_ok(bs)) { V.base = 0; why_not_fat(bs); return false; }
  }
  uint32_t spc = bs[13], res = rd16(bs + 14), nf = bs[16], rootent = rd16(bs + 17);
  uint32_t tot = rd16(bs + 19), fsz = rd16(bs + 22);
  bool f32 = !fsz && !rootent;           /* the BPB itself says FAT32: no FAT16 size, no fixed root directory */
  if (!tot) tot = rd32(bs + 32);
  if (!fsz) fsz = rd32(bs + 36);
  if (!fsz) { why = "BAD BPB (FAT SIZE)"; return false; }
  if (V.base + tot > dev_sectors()) { why = "VOLUME BIGGER THAN CARD"; return false; }
  V.spc = spc; V.fat_start = res; V.nfats = nf; V.fat_secs = fsz; V.root_ent = rootent;
  V.root_start = res + nf * fsz;
  V.root_secs = (rootent * 32 + 511) / 512;
  V.data_start = V.root_start + V.root_secs;
  if (tot <= V.data_start) { why = "BAD BPB (SIZE)"; return false; }
  V.clusters = (tot - V.data_start) / spc;
  /* FAT32 is decided by the BPB (like Linux and Windows do); only without it does the cluster count pick 12 vs 16 */
  V.fat32 = f32;
  V.fat16 = !f32 && V.clusters >= 4085;
  if (!f32 && (!rootent || V.clusters >= 65525)) { why = "BAD BPB (FAT TYPE)"; return false; }
  V.root_clus = V.fat32 ? rd32(bs + 44) : 0;
  V.info_sec = V.fat32 ? rd16(bs + 48) : 0;
  if (V.fat32 && (V.root_clus < 2 || V.root_clus >= V.clusters + 2)) { why = "BAD FAT32 ROOT"; return false; }
  V.cbytes = spc * 512;
  V.ok = true;
  why = "";
  return true;
}
static void resync(void) { if (dev_gen() != V.gen_seen) fs_mount(); }

static inline uint32_t cluster_lba(uint32_t c) { return V.data_start + (c - 2) * V.spc; }

static uint32_t fat_get(uint32_t c) {
  uint32_t off = V.fat32 ? c * 4 : V.fat16 ? c * 2 : c + c / 2, lba = V.fat_start + off / 512, o = off % 512;
  if (V.fat32) return rd32(sec(lba) + o) & 0x0FFFFFFFu;
  uint32_t x = sec(lba)[o];
  x |= (uint32_t)(o + 1 < 512 ? sec(lba)[o + 1] : sec(lba + 1)[0]) << 8;
  if (V.fat16) return x;
  return (c & 1) ? x >> 4 : x & 0xFFF;
}
static uint32_t fat_next(uint32_t c) { /* next cluster, or EOC for end/free/bad/garbage */
  if (c < 2 || c >= V.clusters + 2) return EOC;
  uint32_t x = fat_get(c), bad = V.fat32 ? 0x0FFFFFF7u : V.fat16 ? 0xFFF7u : 0xFF7u;
  return (x < 2 || x >= bad || x >= V.clusters + 2) ? EOC : x;
}

/* ---------------- directory walking ---------------- */
typedef bool (*DirCb)(const uint8_t *e, uint32_t idx, void *ctx); /* return false to stop */

static void dir_walk(uint32_t dir, DirCb cb, void *ctx) {
  uint32_t idx = 0;
  if (!dir && V.fat32) dir = V.root_clus; /* FAT32 root is an ordinary cluster chain */
  if (!dir) {
    for (uint32_t s = 0; s < V.root_secs; s++) {
      const uint8_t *p = sec(V.root_start + s);
      for (int i = 0; i < 16; i++, idx++) { if (p[i * 32] == 0) return; if (!cb(p + i * 32, idx, ctx)) return; }
    }
    return;
  }
  uint32_t c = dir, guard = 0;
  while (c != EOC && guard++ <= V.clusters) {
    for (uint32_t s = 0; s < V.spc; s++) {
      const uint8_t *p = sec(cluster_lba(c) + s);
      for (int i = 0; i < 16; i++, idx++) { if (p[i * 32] == 0) return; if (!cb(p + i * 32, idx, ctx)) return; }
    }
    c = fat_next(c);
  }
}

typedef struct { char lfn[80]; uint8_t ck, nlfn; bool ok; } Lfn;

static uint8_t lfn_ck(const uint8_t *s) {
  uint8_t sum = 0;
  for (int i = 0; i < 11; i++) sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + s[i]);
  return sum;
}

/* feed one 32-byte entry; returns true when `o` holds a visible file/directory */
static bool parse_entry(Lfn *L, const uint8_t *e, uint32_t idx, uint32_t dir, FsEntry *o) {
  if (e[0] == 0xE5) { L->ok = false; L->nlfn = 0; return false; }
  uint8_t attr = e[11];
  if (attr == 0x0F) { /* long-name fragment (they come last-piece-first) */
    static const uint8_t pos[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
    if (e[0] & 0x40) { memset(L->lfn, 0, sizeof L->lfn); L->ck = e[13]; L->ok = true; L->nlfn = 0; }
    L->nlfn++;
    int seq = (e[0] & 0x1F) - 1;
    if (L->ok && seq >= 0 && seq < 5)
      for (int i = 0; i < 13; i++) {
        uint16_t ch = rd16(e + pos[i]);
        L->lfn[seq * 13 + i] = (ch == 0 || ch == 0xFFFF) ? 0 : (ch < 128 ? (char)ch : '?');
      }
    return false;
  }
  bool use = L->ok && L->lfn[0] && lfn_ck(e) == L->ck;
  uint8_t nl = L->nlfn;
  int n = 0;
  if (use) { for (; n < 31 && L->lfn[n]; n++) o->name[n] = L->lfn[n]; }
  else {
    for (int i = 0; i < 8 && e[i] != ' '; i++) o->name[n++] = (char)e[i];
    if (e[8] != ' ') { o->name[n++] = '.'; for (int i = 8; i < 11 && e[i] != ' '; i++) o->name[n++] = (char)e[i]; }
  }
  o->name[n] = 0;
  L->ok = false; L->nlfn = 0;
  if ((attr & 0x08) || (attr & 0x06) || e[0] == '.' || o->name[0] == '.') return false; /* label, hidden/system, dot files */
  int k = 0;
  for (int i = 8; i < 11 && e[i] != ' '; i++) { char c = (char)e[i]; o->ext[k++] = (c >= 'a' && c <= 'z') ? c - 32 : c; }
  o->ext[k] = 0;
  o->cluster = rd16(e + 26) | (V.fat32 ? (uint32_t)rd16(e + 20) << 16 : 0);
  o->size = rd32(e + 28);
  o->dir = (attr & 0x10) != 0;
  o->idx = idx; o->parent = dir; o->nlfn = use ? nl : 0; o->dev = (uint8_t)cur_dev;
  return true;
}

typedef struct { Lfn L; uint32_t dir; FsEntry *out; int max, n; const char *want; } ListCtx;
static bool list_cb(const uint8_t *e, uint32_t idx, void *vc) {
  ListCtx *c = (ListCtx *)vc; FsEntry t;
  memset(&t, 0, sizeof t);
  if (parse_entry(&c->L, e, idx, c->dir, &t)) {
    if (c->want) { if (!strcasecmp(t.name, c->want)) { c->out[0] = t; c->n = 1; return false; } }
    else if (c->n < c->max) c->out[c->n++] = t;
  }
  return c->want ? true : c->n < c->max;
}

int fs_list(uint32_t dir, FsEntry *out, int max) {
  resync();
  if (!V.ok) return 0;
  static ListCtx c;
  memset(&c, 0, sizeof c); c.dir = dir; c.out = out; c.max = max;
  dir_walk(dir, list_cb, &c);
  return c.n;
}
bool fs_find(uint32_t dir, const char *name, FsEntry *out) {
  resync();
  if (!V.ok) return false;
  static ListCtx c;
  memset(&c, 0, sizeof c); c.dir = dir; c.out = out; c.want = name;
  dir_walk(dir, list_cb, &c);
  return c.n == 1;
}
bool fs_ext(const FsEntry *e, const char *ext) { return !strcasecmp(e->ext, ext); }

/* ---------------- file access ---------------- */
const uint8_t *fs_map(const FsEntry *e) { /* only the flash drive can be read in place through XIP */
  fs_use(e->dev);
  if (cur_dev != DEV_FLASH) return NULL;
  resync();
  if (!V.ok || e->dir || !e->size || e->cluster < 2 || e->cluster >= V.clusters + 2) return NULL;
  uint32_t n = (e->size + V.cbytes - 1) / V.cbytes, c = e->cluster;
  for (uint32_t i = 1; i < n; i++) { uint32_t nx = fat_next(c); if (nx != c + 1) return NULL; c = nx; }
  disk_flush(); /* the data must really be in flash before anyone reads it through XIP */
  return disk_flash_ptr(V.base + cluster_lba(e->cluster));
}

uint32_t fs_read(const FsEntry *e, uint32_t off, void *buf, uint32_t len) {
  fs_use(e->dev);
  resync();
  if (!V.ok || e->dir || off >= e->size) return 0;
  if (len > e->size - off) len = e->size - off;
  uint32_t c = e->cluster, idx = off / V.cbytes, skip = idx, co = off % V.cbytes, got = 0, guard = 0;
  int best = -1, lru = 0;
  for (int i = 0; i < NRC; i++) {
    if (rcache[i].first == e->cluster && rcache[i].dev == cur_dev && rcache[i].idx <= idx && (best < 0 || rcache[i].idx > rcache[best].idx)) best = i;
    if (rcache[i].used < rcache[lru].used) lru = i;
  }
  if (best >= 0) { c = rcache[best].c; skip = idx - rcache[best].idx; lru = best; }
  while (skip-- && c != EOC && guard++ <= V.clusters) c = fat_next(c);
  rcache[lru].dev = cur_dev; rcache[lru].first = e->cluster; rcache[lru].idx = idx; rcache[lru].c = c; rcache[lru].used = ++rc_tick;
  while (got < len && c != EOC) {
    while (got < len && co < V.cbytes) {
      uint32_t n = 512 - co % 512;
      if (n > len - got) n = len - got;
      memcpy((uint8_t *)buf + got, sec(cluster_lba(c) + co / 512) + co % 512, n);
      got += n; co += n;
    }
    c = fat_next(c); co = 0;
  }
  return got;
}

uint32_t fs_free_kb(void) { /* 0xFFFFFFFF = unknown (large FAT32 volume without a usable FSInfo) */
  resync();
  if (!V.ok) return 0;
  if (V.fat32) {
    const uint8_t *i = sec(V.info_sec);
    if (V.info_sec && rd32(i) == 0x41615252u && rd32(i + 484) == 0x61417272u && rd32(i + 488) <= V.clusters)
      return (uint32_t)((uint64_t)rd32(i + 488) * V.cbytes / 1024);
    return 0xFFFFFFFFu;
  }
  uint32_t free_c = 0;
  for (uint32_t c = 2; c < V.clusters + 2; c++) if (fat_get(c) == 0) free_c++;
  return (uint32_t)((uint64_t)free_c * V.cbytes / 1024);
}

/* ---------------- writing (delete) ---------------- */
static void put_byte(uint32_t lba, uint32_t o, uint8_t mask, uint8_t val) {
  static uint8_t t[512];
  sec_copy(lba, t);
  t[o] = (uint8_t)((t[o] & ~mask) | (val & mask));
  sec_put(lba, t);
}
static void fat_put(uint32_t c, uint32_t val) {
  uint32_t off = V.fat32 ? c * 4 : V.fat16 ? c * 2 : c + c / 2;
  for (uint32_t k = 0; k < V.nfats; k++) {
    uint32_t base = V.fat_start + k * V.fat_secs;
    #define PB(o_, mask_, val_) put_byte(base + (o_) / 512, (o_) % 512, (mask_), (uint8_t)(val_))
    if (V.fat32) { PB(off, 0xFF, val); PB(off + 1, 0xFF, val >> 8); PB(off + 2, 0xFF, val >> 16); PB(off + 3, 0x0F, val >> 24); }
    else if (V.fat16) { PB(off, 0xFF, val & 0xFF); PB(off + 1, 0xFF, val >> 8); }
    else if (c & 1) { PB(off, 0xF0, (val & 0xF) << 4); PB(off + 1, 0xFF, val >> 4); }
    else { PB(off, 0xFF, val & 0xFF); PB(off + 1, 0x0F, val >> 8); }
    #undef PB
  }
}
static bool dir_locate(uint32_t dir, uint32_t idx, uint32_t *lba, uint32_t *o) {
  uint32_t off = idx * 32;
  if (!dir && V.fat32) dir = V.root_clus;
  if (!dir) { if (idx >= V.root_ent) return false; *lba = V.root_start + off / 512; *o = off % 512; return true; }
  uint32_t c = dir, n = off / V.cbytes;
  while (n-- && c != EOC) c = fat_next(c);
  if (c == EOC) return false;
  uint32_t in = off % V.cbytes;
  *lba = cluster_lba(c) + in / 512; *o = in % 512;
  return true;
}

bool fs_delete(const FsEntry *e) {
  fs_use(e->dev);
  resync();
  rc_clear();
  if (!V.ok) return false;
  if (e->dir) { FsEntry t; if (fs_list(e->cluster, &t, 1) > 0) return false; } /* only empty directories */
  for (uint32_t i = e->idx - e->nlfn; i <= e->idx; i++) { /* mark long-name pieces + short entry deleted */
    uint32_t lba, o;
    if (!dir_locate(e->parent, i, &lba, &o)) return false;
    put_byte(lba, o, 0xFF, 0xE5);
  }
  uint32_t c = e->cluster, guard = 0;
  while (c != EOC && c >= 2 && guard++ <= V.clusters) { uint32_t n = fat_next(c); fat_put(c, 0); c = n; }
  dev_flush();
  return true;
}

/* ---------------- creating / replacing a file (save games, save states) ---------------- */
static bool name11(const char *name, uint8_t out[11]) { /* "NAME.EXT" -> 8.3 directory form, plain upper-case names only */
  memset(out, ' ', 11);
  int n = 0, k = 0; bool ext = false;
  for (const char *p = name; *p; p++) {
    char c = *p;
    if (c == '.') { if (ext || n == 0) return false; ext = true; continue; }
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    if (!ext) { if (n >= 8) return false; out[n++] = (uint8_t)c; }
    else { if (k >= 3) return false; out[8 + k++] = (uint8_t)c; }
  }
  return n > 0;
}

typedef struct { const uint8_t *want; int32_t exact, freeslot; uint32_t next; } SlotCtx;
static bool slot_cb(const uint8_t *e, uint32_t idx, void *vc) {
  SlotCtx *c = (SlotCtx *)vc;
  c->next = idx + 1;
  if (e[0] == 0xE5) { if (c->freeslot < 0) c->freeslot = (int32_t)idx; return true; }
  if (e[11] != 0x0F && !(e[11] & 0x08) && !memcmp(e, c->want, 11)) { c->exact = (int32_t)idx; return false; }
  return true;
}

static uint32_t fsinfo_hint(void) { /* FAT32: where the last allocation ended, 2 if unknown */
  if (!V.fat32 || !V.info_sec) return 2;
  const uint8_t *i = sec(V.info_sec);
  uint32_t h = rd32(i + 492);
  return (rd32(i) == 0x41615252u && rd32(i + 484) == 0x61417272u && h >= 2 && h < V.clusters + 2) ? h : 2;
}
static uint32_t alloc_cluster(uint32_t from) { /* first free cluster at or after `from` (wraps once), 0 if the volume is full */
  if (from < 2 || from >= V.clusters + 2) from = 2;
  for (uint32_t c = from; c < V.clusters + 2; c++) if (fat_get(c) == 0) return c;
  for (uint32_t c = 2; c < from; c++) if (fat_get(c) == 0) return c;
  return 0;
}
static uint32_t free_chain(uint32_t c) { /* returns how many clusters it freed */
  uint32_t guard = 0, n = 0;
  while (c != EOC && c >= 2 && guard++ <= V.clusters) { uint32_t nx = fat_next(c); fat_put(c, 0); c = nx; n++; }
  return n;
}
static bool dir_extend(uint32_t dir) { /* append one empty cluster to a sub-directory (or the FAT32 root) */
  static const uint8_t zero[512];
  if (!dir && V.fat32) dir = V.root_clus;
  if (!dir) return false; /* the FAT12/16 root is a fixed-size table */
  uint32_t c = dir, nx, guard = 0;
  while ((nx = fat_next(c)) != EOC && guard++ <= V.clusters) c = nx;
  uint32_t n = alloc_cluster(2);
  if (!n) return false;
  fat_put(n, V.fat32 ? 0x0FFFFFFFu : V.fat16 ? 0xFFFFu : 0xFFFu); fat_put(c, n);
  for (uint32_t s = 0; s < V.spc; s++) sec_put(cluster_lba(n) + s, zero);
  return true;
}

/* Creates `name` (8.3: NAME.EXT) in directory `dir` (0 = root) on the selected volume, or replaces the file that
 * has that name. The new data is written first and the old clusters are freed last, so a power cut leaves either
 * the old or the new file. */
bool fs_write_file(uint32_t dir, const char *name, const void *data, uint32_t len) {
  static uint8_t tmp[512];
  uint8_t nm[11];
  resync();
  rc_clear();
  if (!V.ok || !name11(name, nm)) return false;
  SlotCtx sc = {nm, -1, -1, 0};
  dir_walk(dir, slot_cb, &sc);
  uint32_t slot = sc.exact >= 0 ? (uint32_t)sc.exact : sc.freeslot >= 0 ? (uint32_t)sc.freeslot : sc.next;
  uint32_t lba, off, old = 0;
  if (!dir_locate(dir, slot, &lba, &off)) { /* the directory is full: grow it (not possible for the FAT12/16 root) */
    if (!dir_extend(dir) || !dir_locate(dir, slot, &lba, &off)) return false;
  }
  if (sc.exact >= 0) { const uint8_t *e = sec(lba) + off; old = rd16(e + 26) | (V.fat32 ? (uint32_t)rd16(e + 20) << 16 : 0); }

  uint32_t eoc = V.fat32 ? 0x0FFFFFFFu : V.fat16 ? 0xFFFFu : 0xFFFu;
  uint32_t first = 0, prev = 0, pos = 0, used = 0, last = 0;
  uint32_t want = len ? (len + V.cbytes - 1) / V.cbytes : 0, from = fsinfo_hint();
  const uint8_t *src = (const uint8_t *)data;
  for (uint32_t i = 0; i < want; i++) {
    uint32_t c = alloc_cluster(from);
    if (!c) { free_chain(first); return false; } /* card full: leave everything as it was */
    fat_put(c, eoc);
    if (prev) fat_put(prev, c); else first = c;
    prev = c; last = c; from = c + 1; used++;
    for (uint32_t sct = 0; sct < V.spc && pos < len; sct++, pos += 512) {
      uint32_t n = len - pos < 512 ? len - pos : 512;
      const uint8_t *p = src + pos;
      if (n < 512) { memset(tmp, 0, 512); memcpy(tmp, p, n); p = tmp; }
      sec_put(cluster_lba(c) + sct, p);
    }
  }
  uint8_t ent[32];
  memset(ent, 0, sizeof ent);
  memcpy(ent, nm, 11); ent[11] = 0x20;
  wr16(ent + 16, 0x5C21); wr16(ent + 18, 0x5C21); wr16(ent + 24, 0x5C21); /* 2026-01-01: there is no clock */
  wr16(ent + 20, V.fat32 ? first >> 16 : 0); wr16(ent + 26, first & 0xFFFF); wr32(ent + 28, len);
  sec_copy(lba, tmp);
  memcpy(tmp + off, ent, 32);
  sec_put(lba, tmp);
  uint32_t freed = old ? free_chain(old) : 0;
  if (V.fat32 && V.info_sec && (used || freed)) { /* keep the free-cluster hint roughly right for other systems */
    const uint8_t *i = sec(V.info_sec);
    if (rd32(i) == 0x41615252u && rd32(i + 484) == 0x61417272u) {
      uint32_t fc = rd32(i + 488), nf = last ? last + 1 : fsinfo_hint();
      uint8_t nb[8]; wr32(nb, fc <= V.clusters && fc + freed >= used && fc + freed - used <= V.clusters ? fc + freed - used : fc); wr32(nb + 4, nf);
      for (int k = 0; k < 8; k++) put_byte(V.info_sec, 488 + (uint32_t)k, 0xFF, nb[k]);
    }
  }
  dev_flush();
  V.gen_seen = dev_gen(); /* our own write: don't re-mount */
  return true;
}

/* ---------------- quick format ---------------- */
bool fs_mkfs(void) { /* flash drive only */
  fs_use(DEV_FLASH);
  if (!disk_ok()) return false;
  static uint8_t s[512];
  uint32_t tot = FS_SECTORS, spc = 4, root_ent = 128, root_secs = root_ent * 32 / 512, fsz = 1;
  while (tot / spc >= 4000) spc <<= 1;                        /* keep the cluster count in FAT12 range */
  for (int it = 0; it < 4; it++) {
    uint32_t clusters = (tot - 1 - 2 * fsz - root_secs) / spc;
    fsz = (((clusters + 2) * 3 + 1) / 2 + 511) / 512;
  }
  memset(s, 0, sizeof s);
  s[0] = 0xEB; s[1] = 0x3C; s[2] = 0x90;
  memcpy(s + 3, "SPRIGOS ", 8);
  wr16(s + 11, 512); s[13] = (uint8_t)spc; wr16(s + 14, 1); s[16] = 2; wr16(s + 17, root_ent);
  wr16(s + 19, tot < 65536 ? tot : 0); s[21] = 0xF8; wr16(s + 22, fsz);
  wr16(s + 24, 32); wr16(s + 26, 2); wr32(s + 28, 0); wr32(s + 32, tot < 65536 ? 0 : tot);
  s[36] = 0x80; s[38] = 0x29; wr32(s + 39, 0x53505247);
  memcpy(s + 43, "SPRIG DRIVE", 11); memcpy(s + 54, "FAT12   ", 8);
  s[510] = 0x55; s[511] = 0xAA;
  if (!disk_write(0, s)) return false;
  for (uint32_t k = 0; k < 2; k++)
    for (uint32_t i = 0; i < fsz; i++) {
      memset(s, 0, sizeof s);
      if (i == 0) { s[0] = 0xF8; s[1] = 0xFF; s[2] = 0xFF; }
      disk_write(1 + k * fsz + i, s);
    }
  memset(s, 0, sizeof s);
  for (uint32_t i = 0; i < root_secs; i++) disk_write(1 + 2 * fsz + i, s);
  disk_flush();
  return fs_mount();
}
/* Select a device and (re)mount it. For the SD card this fully re-initialises the card first, so it also
 * picks up a card that was inserted or swapped since last time. */
bool fs_attach(int dev) {
  fs_use(dev);
  if (dev != DEV_SD) return fs_mount();

  /* Battery-powered starts can be marginal when the display backlight is on.  The caller
   * blanks it during initial attach; retry the card's power-up sequence instead of
   * immediately reporting an empty/unformatted card. */
  if (!sd_flush()) { why = "SD WRITE FAILED"; return false; }
  for (int attempt = 0; attempt < 3; attempt++) {
    if (sd_init() && fs_mount()) return true;
    if (attempt != 2) sleep_us(120000);
  }
  return false;
}
