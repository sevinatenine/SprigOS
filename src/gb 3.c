/* Game Boy (DMG) emulator core: SM83 CPU, MBC1/2/3/5, timer, scanline PPU, 4-channel APU.
 * Timing is instruction-accurate (each opcode's cycles are added after it runs); plenty for DMG games. */
#include "gb.h"
#include <string.h>
#include <stddef.h>

#ifdef GB_PICO
#include "pico.h"
#define GB_FAST(name) __not_in_flash_func(name)
#else
#define GB_FAST(name) name
#endif

enum { F_Z = 0x80, F_N = 0x40, F_H = 0x20, F_C = 0x10 };
enum { MBC_NONE, MBC_1, MBC_2, MBC_3, MBC_5 };

/* ---- ROM page pool ---- */
static bool page_mapped(const Gb *g, int slot) {
  const uint8_t *b = g->pool + ((uint32_t)slot << GB_PAGE_SHIFT);
  for (int i = 0; i < 8; i++) if (g->rd_map[i] == b) return true;
  return false;
}
/* drop the fast-path entries of ROM regions lo..hi-1 and stamp their pages as just used, so LRU stays honest
 * (mapped pages are not stamped on every read any more) */
static void unmap_rom(Gb *g, int lo, int hi) {
  for (int i = lo; i < hi; i++)
    if (g->rd_map[i]) {
      g->page_use[(g->rd_map[i] - g->pool) >> GB_PAGE_SHIFT] = ++g->use_tick;
      g->rd_map[i] = NULL;
    }
}
static int load_page(Gb *g, uint32_t p) {
  int s = -1;
  for (int i = 0; i < g->npool; i++) if (g->page_in[i] < 0) { s = i; break; }
  if (s < 0) {
    for (int pass = 0; pass < 2 && s < 0; pass++) {
      uint32_t best = 0xFFFFFFFFu;
      for (int i = 0; i < g->npool; i++) if (g->page_use[i] < best && !page_mapped(g, i)) { best = g->page_use[i]; s = i; }
      if (s < 0) unmap_rom(g, 0, 8); /* tiny pool: everything was mapped; unmap and pick again */
    }
    g->slot_of[g->page_in[s]] = 0xFF;
  }
  uint8_t *d = g->pool + ((uint32_t)s << GB_PAGE_SHIFT);
  uint32_t want = GB_PAGE_SIZE, off = p << GB_PAGE_SHIFT;
  if (off + want > g->rom_size) want = g->rom_size - off;
  uint32_t got = g->read_rom(g->read_ctx, off, d, want);
  if (got < GB_PAGE_SIZE) { memset(d + got, 0xFF, GB_PAGE_SIZE - got); if (!got) g->rom_fail = true; }
  g->page_in[s] = (int16_t)p; g->slot_of[p] = (uint8_t)s; g->page_loads++;
  g->page_use[s] = ++g->use_tick;
  return s;
}
/* base pointer of the pool page holding ROM byte offset `off` (loading it if needed); NULL past the end of the ROM */
static uint8_t *rom_page(Gb *g, uint32_t off) {
  if (off >= g->rom_size) return NULL;
  uint32_t p = off >> GB_PAGE_SHIFT;
  int s = g->slot_of[p];
  if (s == 0xFF) s = load_page(g, p);
  g->page_use[s] = ++g->use_tick;
  return g->pool + ((uint32_t)s << GB_PAGE_SHIFT);
}

/* ---- mappers ---- */
static void mbc_update(Gb *g) {
  uint32_t nb = g->rom_banks, full = 1, b0 = 0;
  switch (g->mbc) {
    case MBC_1: {
      uint32_t hi = g->ram_bank & 3, lo = g->rom_bank & 0x1F;
      if (!lo) lo = 1;
      full = lo | (hi << 5);
      b0 = g->mbc_mode ? (hi << 5) : 0;
    } break;
    case MBC_2: full = g->rom_bank & 0xF; if (!full) full = 1; break;
    case MBC_3: full = g->rom_bank & 0x7F; if (!full) full = 1; break;
    case MBC_5: full = g->rom_bank & 0x1FF; break;
    default: full = 1; break;
  }
  uint32_t n0 = (b0 & (nb - 1)) << 14, n1 = ((full & (nb - 1)) << 14) - 0x4000;
  if (n0 != g->rom_off0) { unmap_rom(g, 0, 4); g->rom_off0 = n0; }
  if (n1 != g->rom_off1) { unmap_rom(g, 4, 8); g->rom_off1 = n1; }
}

static uint8_t eram_rd(Gb *g, uint16_t a) {
  if (!g->mbc_ram_en) return 0xFF;
  if (g->mbc == MBC_2) return g->eram[a & 0x1FF] | 0xF0;
  if (g->mbc == MBC_3 && g->ram_bank >= 8) return g->ram_bank <= 0x0C ? g->rtc_lat[g->ram_bank - 8] : 0xFF;
  if (!g->ram_size) return 0xFF;
  uint32_t bank = g->mbc == MBC_1 ? (g->mbc_mode ? g->ram_bank & 3 : 0) : g->mbc == MBC_3 ? g->ram_bank & 3 : g->ram_bank & 0xF;
  return g->eram[(((bank << 13) + (a & 0x1FFF))) & (g->ram_size - 1)];
}
static void eram_wr(Gb *g, uint16_t a, uint8_t v) {
  if (!g->mbc_ram_en) return;
  if (g->mbc == MBC_2) { g->eram[a & 0x1FF] = v & 0x0F; g->ram_dirty = true; return; }
  if (g->mbc == MBC_3 && g->ram_bank >= 8) {
    if (g->ram_bank <= 0x0C) {
      static const uint8_t mask[5] = {0x3F, 0x3F, 0x1F, 0xFF, 0xC1};
      g->rtc[g->ram_bank - 8] = v & mask[g->ram_bank - 8];
      if (g->ram_bank == 8) g->rtc_sub = 0;
      g->ram_dirty = true;
    }
    return;
  }
  if (!g->ram_size) return;
  uint32_t bank = g->mbc == MBC_1 ? (g->mbc_mode ? g->ram_bank & 3 : 0) : g->mbc == MBC_3 ? g->ram_bank & 3 : g->ram_bank & 0xF;
  g->eram[(((bank << 13) + (a & 0x1FFF))) & (g->ram_size - 1)] = v;
  g->ram_dirty = true;
}

static void mbc_wr(Gb *g, uint16_t a, uint8_t v) {
  switch (g->mbc) {
    case MBC_1:
      if (a < 0x2000) g->mbc_ram_en = (v & 0xF) == 0xA;
      else if (a < 0x4000) g->rom_bank = v & 0x1F;
      else if (a < 0x6000) g->ram_bank = v & 3;
      else g->mbc_mode = v & 1;
      break;
    case MBC_2:
      if (a < 0x4000) { if (a & 0x100) g->rom_bank = v & 0xF; else g->mbc_ram_en = (v & 0xF) == 0xA; }
      break;
    case MBC_3:
      if (a < 0x2000) g->mbc_ram_en = (v & 0xF) == 0xA;
      else if (a < 0x4000) g->rom_bank = v & 0x7F;
      else if (a < 0x6000) g->ram_bank = v;
      else { if (g->rtc_latch == 0 && v == 1) memcpy(g->rtc_lat, g->rtc, 5); g->rtc_latch = v; }
      break;
    case MBC_5:
      if (a < 0x2000) g->mbc_ram_en = (v & 0xF) == 0xA;
      else if (a < 0x3000) g->rom_bank = (uint16_t)((g->rom_bank & 0x100) | v);
      else if (a < 0x4000) g->rom_bank = (uint16_t)((g->rom_bank & 0xFF) | ((v & 1) << 8));
      else if (a < 0x6000) g->ram_bank = v & 0xF;
      break;
    default: break;
  }
  mbc_update(g);
}

static void rtc_tick(Gb *g) {
  if (g->rtc[4] & 0x40) return;
  if (++g->rtc[0] < 60) return;
  g->rtc[0] = 0;
  if (++g->rtc[1] < 60) return;
  g->rtc[1] = 0;
  if (++g->rtc[2] < 24) return;
  g->rtc[2] = 0;
  uint16_t day = (uint16_t)(g->rtc[3] | ((g->rtc[4] & 1) << 8)) + 1;
  if (day > 511) { day = 0; g->rtc[4] |= 0x80; }
  g->rtc[3] = (uint8_t)day;
  g->rtc[4] = (uint8_t)((g->rtc[4] & 0xFE) | (day >> 8));
}

/* ---- APU ---- */
static const uint8_t ch_base[4] = {0x00, 0x05, 0x0A, 0x0F};
static const uint8_t duty_tab[4] = {0x01, 0x81, 0x87, 0x7E};

static int sweep_calc(Gb *g) {
  int sh = g->nr[0] & 7, d = g->sweep_shadow >> sh;
  int nf = (g->nr[0] & 8) ? g->sweep_shadow - d : g->sweep_shadow + d;
  if (nf > 2047) g->ch_on[0] = 0;
  return nf;
}
static void apu_trigger(Gb *g, int c) {
  const uint8_t *r = &g->nr[ch_base[c]];
  bool dac = c == 2 ? (g->nr[0x0A] & 0x80) != 0 : (r[2] & 0xF8) != 0;
  g->ch_on[c] = dac;
  if (!g->ch_len[c]) g->ch_len[c] = c == 2 ? 256 : 64;
  g->ch_phase[c] = 0;
  if (c != 2) { g->ch_vol[c] = r[2] >> 4; g->ch_env_ctr[c] = (r[2] & 7) ? (r[2] & 7) : 8; }
  if (c == 0) {
    int per = (r[0] >> 4) & 7, sh = r[0] & 7;
    g->sweep_shadow = (uint16_t)(r[3] | ((r[4] & 7) << 8));
    g->sweep_ctr = per ? (uint8_t)per : 8;
    g->sweep_en = per || sh;
    if (sh) sweep_calc(g);
  }
  if (c == 2) g->wave_pos = 0;
  if (c == 3) g->lfsr = 0x7FFF;
}
static void apu_clear(Gb *g) {
  memset(g->nr, 0, 0x20);
  memset(g->ch_on, 0, sizeof g->ch_on); memset(g->ch_len, 0, sizeof g->ch_len);
  g->sweep_en = 0; g->fs_step = 0;
}
static const uint8_t nr_or[0x17] = {0x80, 0x3F, 0x00, 0xFF, 0xBF, 0xFF, 0x3F, 0x00, 0xFF, 0xBF, 0x7F, 0xFF, 0x9F, 0xFF, 0xBF,
                                    0xFF, 0xFF, 0x00, 0x00, 0xBF, 0x00, 0x00, 0x70};
static uint8_t apu_rd(Gb *g, uint16_t a) {
  int i = a - 0xFF10;
  if (i >= 0x20) return g->nr[i];
  if (i > 0x16) return 0xFF;
  if (i == 0x16) return (uint8_t)(0x70 | (g->apu_on ? 0x80 : 0) | g->ch_on[0] | (g->ch_on[1] << 1) | (g->ch_on[2] << 2) | (g->ch_on[3] << 3));
  return g->nr[i] | nr_or[i];
}
static void apu_wr(Gb *g, uint16_t a, uint8_t v) {
  int i = a - 0xFF10;
  if (i >= 0x20) { g->nr[i] = v; return; }
  if (i > 0x16) return;
  if (i == 0x16) {
    bool on = (v & 0x80) != 0;
    if (!on && g->apu_on) apu_clear(g);
    g->apu_on = on;
    return;
  }
  if (!g->apu_on) return;
  g->nr[i] = v;
  switch (i) {
    case 0x01: g->ch_len[0] = (uint16_t)(64 - (v & 63)); break;
    case 0x06: g->ch_len[1] = (uint16_t)(64 - (v & 63)); break;
    case 0x0B: g->ch_len[2] = (uint16_t)(256 - v); break;
    case 0x10: g->ch_len[3] = (uint16_t)(64 - (v & 63)); break;
    case 0x02: if (!(v & 0xF8)) g->ch_on[0] = 0; break;
    case 0x07: if (!(v & 0xF8)) g->ch_on[1] = 0; break;
    case 0x11: if (!(v & 0xF8)) g->ch_on[3] = 0; break;
    case 0x0A: if (!(v & 0x80)) g->ch_on[2] = 0; break;
    case 0x04: if (v & 0x80) apu_trigger(g, 0); break;
    case 0x09: if (v & 0x80) apu_trigger(g, 1); break;
    case 0x0E: if (v & 0x80) apu_trigger(g, 2); break;
    case 0x13: if (v & 0x80) apu_trigger(g, 3); break;
    default: break;
  }
}

static void GB_FAST(apu_fs_clock)(Gb *g) {
  int s = g->fs_step; g->fs_step = (g->fs_step + 1) & 7;
  if (!(s & 1))
    for (int c = 0; c < 4; c++)
      if ((g->nr[ch_base[c] + 4] & 0x40) && g->ch_len[c] && --g->ch_len[c] == 0) g->ch_on[c] = 0;
  if (s == 2 || s == 6) {
    if (g->sweep_ctr && --g->sweep_ctr == 0) {
      int per = (g->nr[0] >> 4) & 7;
      g->sweep_ctr = per ? (uint8_t)per : 8;
      if (g->sweep_en && per) {
        int nf = sweep_calc(g);
        if (g->ch_on[0] && (g->nr[0] & 7)) {
          g->sweep_shadow = (uint16_t)nf;
          g->nr[3] = (uint8_t)nf; g->nr[4] = (uint8_t)((g->nr[4] & 0xF8) | (nf >> 8));
          sweep_calc(g);
        }
      }
    }
  }
  if (s == 7) {
    for (int c = 0; c < 4; c++) {
      if (c == 2) continue;
      uint8_t r2 = g->nr[ch_base[c] + 2]; int per = r2 & 7;
      if (per && g->ch_env_ctr[c] && --g->ch_env_ctr[c] == 0) {
        g->ch_env_ctr[c] = (uint8_t)per;
        if (r2 & 8) { if (g->ch_vol[c] < 15) g->ch_vol[c]++; } else if (g->ch_vol[c] > 0) g->ch_vol[c]--;
      }
    }
  }
}

static int GB_FAST(apu_sample)(Gb *g, uint32_t n) {
  if (!g->apu_on) return 0;
  int out[4] = {0, 0, 0, 0};
  for (int c = 0; c < 2; c++) {
    if (!g->ch_on[c]) continue;
    const uint8_t *r = &g->nr[ch_base[c]];
    uint32_t period = (uint32_t)(2048 - (r[3] | ((r[4] & 7) << 8))) * 4;
    g->ch_phase[c] += n;
    if (g->ch_phase[c] >= period) { uint32_t st = g->ch_phase[c] / period; g->ch_phase[c] -= st * period; g->duty_pos[c] = (uint8_t)((g->duty_pos[c] + st) & 7); }
    out[c] = (duty_tab[r[1] >> 6] >> g->duty_pos[c]) & 1 ? g->ch_vol[c] : 0;
  }
  if (g->ch_on[2] && (g->nr[0x0A] & 0x80)) {
    uint32_t period = (uint32_t)(2048 - (g->nr[0x0D] | ((g->nr[0x0E] & 7) << 8))) * 2;
    g->ch_phase[2] += n;
    if (g->ch_phase[2] >= period) { uint32_t st = g->ch_phase[2] / period; g->ch_phase[2] -= st * period; g->wave_pos = (uint8_t)((g->wave_pos + st) & 31); }
    uint8_t byte = g->nr[0x20 + (g->wave_pos >> 1)];
    int nib = (g->wave_pos & 1) ? byte & 15 : byte >> 4;
    static const uint8_t sh[4] = {4, 0, 1, 2};
    out[2] = nib >> sh[(g->nr[0x0C] >> 5) & 3];
  }
  if (g->ch_on[3]) {
    int nr43 = g->nr[0x12], shift = nr43 >> 4, div = nr43 & 7;
    if (shift < 14) {
      uint32_t period = (uint32_t)(div ? div * 16 : 8) << shift;
      g->ch_phase[3] += n;
      uint32_t st = g->ch_phase[3] / period;
      g->ch_phase[3] -= st * period;
      if (st > 64) st = 64;
      while (st--) {
        uint16_t x = (uint16_t)((g->lfsr ^ (g->lfsr >> 1)) & 1);
        g->lfsr = (uint16_t)((g->lfsr >> 1) | (x << 14));
        if (nr43 & 8) g->lfsr = (uint16_t)((g->lfsr & ~0x40) | (x << 6));
      }
    }
    out[3] = (g->lfsr & 1) ? 0 : g->ch_vol[3];
  }
  int pan = g->nr[0x15], mix = 0;
  for (int c = 0; c < 4; c++) if (pan & (0x11 << c)) mix += out[c];
  int l = (g->nr[0x14] >> 4) & 7, r = g->nr[0x14] & 7, mv = (l > r ? l : r) + 1;
  return mix * mv * 36;
}

static void GB_FAST(apu_run)(Gb *g, int cyc) {
  g->fs_ctr += (uint32_t)cyc;
  while (g->fs_ctr >= 8192) { g->fs_ctr -= 8192; if (g->apu_on) apu_fs_clock(g); }
  if (!g->aout) return;
  g->a_acc += (uint32_t)cyc * GB_AUDIO_RATE;
  while (g->a_acc >= 4194304u) {
    g->a_acc -= 4194304u;
    uint32_t n = 190 + ((++g->a_count % 5) == 0);
    int x = apu_sample(g, n);
    int y = x - g->hp;
    g->hp += (x - g->hp) >> 9;
    if (y > 32767) y = 32767;
    if (y < -32768) y = -32768;
    if (g->aout_n < g->aout_cap) g->aout[g->aout_n++] = (int16_t)y;
  }
}

static void GB_FAST(apu_sync)(Gb *g) { int c = g->apu_pend; if (c) { g->apu_pend = 0; apu_run(g, c); } }

/* ---- PPU ---- */
static void GB_FAST(stat_update)(Gb *g) {
  int mode = (g->lcdc & 0x80) ? g->ppu_mode : 0, line = 0;
  if ((g->lcdc & 0x80) && g->ly == g->lyc && (g->stat & 0x40)) line = 1;
  if (mode == 0 && (g->stat & 0x08)) line = 1;
  if (mode == 1 && (g->stat & 0x10)) line = 1;
  if (mode == 2 && (g->stat & 0x20)) line = 1;
  if (line && !g->stat_line) g->if_reg |= 2;
  g->stat_line = (uint8_t)line;
}

static void GB_FAST(render_line)(Gb *g) {
  int y = g->ly;
  uint16_t line[GB_W];
  uint8_t *lb = g->line_bg;
  const uint8_t *vram = g->vram;
  uint8_t lcdc = g->lcdc;
  if (lcdc & 1) {
    int sy = (g->scy + y) & 255, ty = sy & 7;
    const uint8_t *map = vram + ((lcdc & 8) ? 0x1C00 : 0x1800) + (sy >> 3) * 32;
    int mx = (g->scx >> 3) & 31, fine = g->scx & 7, px = 0;
    while (px < GB_W) {
      uint8_t t = map[mx];
      int ta = (lcdc & 0x10) ? t * 16 : 0x1000 + (int8_t)t * 16;
      uint8_t lo = vram[ta + ty * 2], hi = vram[ta + ty * 2 + 1];
      for (int b = fine; b < 8 && px < GB_W; b++, px++) { int bit = 7 - b; lb[px] = (uint8_t)(((lo >> bit) & 1) | (((hi >> bit) & 1) << 1)); }
      fine = 0; mx = (mx + 1) & 31;
    }
    if ((lcdc & 0x20) && y >= g->wy && g->wx <= 166) {
      int wx0 = g->wx - 7, wl = g->win_line;
      const uint8_t *wmap = vram + ((lcdc & 0x40) ? 0x1C00 : 0x1800) + (wl >> 3) * 32;
      int wty = wl & 7;
      for (int px2 = wx0 < 0 ? 0 : wx0; px2 < GB_W;) {
        int off = px2 - wx0, tx = off >> 3, fn = off & 7;
        uint8_t t = wmap[tx & 31];
        int ta = (lcdc & 0x10) ? t * 16 : 0x1000 + (int8_t)t * 16;
        uint8_t lo = vram[ta + wty * 2], hi = vram[ta + wty * 2 + 1];
        for (int b = fn; b < 8 && px2 < GB_W; b++, px2++) { int bit = 7 - b; lb[px2] = (uint8_t)(((lo >> bit) & 1) | (((hi >> bit) & 1) << 1)); }
      }
    }
  } else memset(lb, 0, GB_W);
  const uint16_t *bp = g->pal[0];
  uint8_t bgp = g->bgp;
  for (int x = 0; x < GB_W; x++) line[x] = bp[(bgp >> (lb[x] * 2)) & 3];

  if (lcdc & 2) {
    int h = (lcdc & 4) ? 16 : 8, n = 0;
    uint8_t idx[10]; int16_t sx[10];
    for (int i = 0; i < 40 && n < 10; i++) {
      int sy = g->oam[i * 4] - 16;
      if (y >= sy && y < sy + h) {
        int x = g->oam[i * 4 + 1] - 8, k = n++;
        while (k > 0 && sx[k - 1] > x) { sx[k] = sx[k - 1]; idx[k] = idx[k - 1]; k--; }
        sx[k] = (int16_t)x; idx[k] = (uint8_t)i;
      }
    }
    uint8_t drawn[GB_W];
    memset(drawn, 0, sizeof drawn);
    for (int s = 0; s < n; s++) {
      const uint8_t *o = &g->oam[idx[s] * 4];
      int ln = y - (o[0] - 16), attr = o[3], tile = o[2];
      if (attr & 0x40) ln = h - 1 - ln;
      if (h == 16) tile &= 0xFE;
      int ta = tile * 16 + ln * 2;
      uint8_t lo = vram[ta], hi = vram[ta + 1];
      const uint16_t *sp = g->pal[(attr & 0x10) ? 2 : 1];
      uint8_t pv = (attr & 0x10) ? g->obp1 : g->obp0;
      for (int bx = 0; bx < 8; bx++) {
        int px = sx[s] + bx;
        if (px < 0 || px >= GB_W || drawn[px]) continue;
        int bit = (attr & 0x20) ? bx : 7 - bx;
        int ci = ((lo >> bit) & 1) | (((hi >> bit) & 1) << 1);
        if (!ci) continue;
        drawn[px] = 1;
        if ((attr & 0x80) && lb[px]) continue;
        line[px] = sp[(pv >> (ci * 2)) & 3];
      }
    }
  }
  int rows = g->dst_rows, r = (y * rows) / GB_H;
  uint16_t *d = g->dst + r * g->dst_stride;
  if (y > 0 && ((y - 1) * rows) / GB_H == r) {
    for (int x = 0; x < GB_W; x++) d[x] = (uint16_t)(((d[x] & 0xF7DE) >> 1) + ((line[x] & 0xF7DE) >> 1));
  } else memcpy(d, line, sizeof line);
}

/* dots until the next PPU event (mode change / line end); until then ppu_step has nothing to do */
static inline void GB_FAST(ppu_calc_need)(Gb *g) {
  if (!(g->lcdc & 0x80)) { g->ppu_need = 0x7FFFFFFF; return; }
  int lim = g->ly < 144 ? (g->ppu_mode == 2 ? 80 : g->ppu_mode == 3 ? 252 : 456) : 456;
  int n = lim - (int)g->ppu_dot;
  g->ppu_need = n > 0 ? n : 1;
}

static void GB_FAST(ppu_step)(Gb *g, int cyc) {
  if (!(g->lcdc & 0x80)) return;
  g->ppu_dot += (uint32_t)cyc;
  for (;;) {
    if (g->ly < 144) {
      if (g->ppu_mode == 2) { if (g->ppu_dot >= 80) { g->ppu_mode = 3; continue; } break; }
      if (g->ppu_mode == 3) {
        if (g->ppu_dot >= 252) {
          if (g->dst) render_line(g);
          g->ppu_mode = 0; stat_update(g); continue;
        }
        break;
      }
      if (g->ppu_dot >= 456) {
        g->ppu_dot -= 456;
        if ((g->lcdc & 0x20) && (g->lcdc & 1) && g->ly >= g->wy && g->wx <= 166) g->win_line++;
        g->ly++;
        if (g->ly == 144) { g->ppu_mode = 1; g->if_reg |= 1; } else g->ppu_mode = 2;
        stat_update(g); continue;
      }
      break;
    }
    if (g->ppu_dot >= 456) {
      g->ppu_dot -= 456;
      if (++g->ly > 153) { g->ly = 0; g->win_line = 0; g->ppu_mode = 2; }
      stat_update(g); continue;
    }
    break;
  }
  ppu_calc_need(g);
}

/* ---- timer + I/O ---- */
static const uint8_t tac_shift[4] = {10, 4, 6, 8};
static inline void tima_inc(Gb *g) { if (++g->tima == 0) g->tima_reload = 4; }

static inline void GB_FAST(timer_step)(Gb *g, int cyc) {
  uint32_t old = g->div;
  g->div = (uint16_t)(old + (uint32_t)cyc);
  if (g->tima_reload > 0) {
    g->tima_reload -= cyc;
    if (g->tima_reload <= 0) { g->tima_reload = 0; g->tima = g->tma; g->if_reg |= 4; }
  }
  if (g->tac & 4) {
    int sh = tac_shift[g->tac & 3];
    uint32_t n = ((old + (uint32_t)cyc) >> sh) - (old >> sh);
    while (n--) tima_inc(g);
  }
}

static uint8_t GB_FAST(io_rd)(Gb *g, uint16_t a) {
  switch (a) {
    case 0xFF00: {
      uint8_t k = 0x0F;
      if (!(g->joy_sel & 0x10)) k &= (uint8_t)~(g->joy_keys & 0x0F);
      if (!(g->joy_sel & 0x20)) k &= (uint8_t)~(g->joy_keys >> 4);
      return (uint8_t)(0xC0 | g->joy_sel | k);
    }
    case 0xFF01: return g->sb;
    case 0xFF02: return g->sc | 0x7E;
    case 0xFF04: return (uint8_t)(g->div >> 8);
    case 0xFF05: return g->tima;
    case 0xFF06: return g->tma;
    case 0xFF07: return g->tac | 0xF8;
    case 0xFF0F: return g->if_reg | 0xE0;
    case 0xFF40: return g->lcdc;
    case 0xFF41: {
      int mode = (g->lcdc & 0x80) ? g->ppu_mode : 0;
      int co = ((g->lcdc & 0x80) && g->ly == g->lyc) ? 4 : 0;
      return (uint8_t)(0x80 | (g->stat & 0x78) | co | mode);
    }
    case 0xFF42: return g->scy;
    case 0xFF43: return g->scx;
    case 0xFF44: return (g->lcdc & 0x80) ? g->ly : 0;
    case 0xFF45: return g->lyc;
    case 0xFF46: return g->dma;
    case 0xFF47: return g->bgp;
    case 0xFF48: return g->obp0;
    case 0xFF49: return g->obp1;
    case 0xFF4A: return g->wy;
    case 0xFF4B: return g->wx;
    default: break;
  }
  if (a >= 0xFF10 && a <= 0xFF3F) { apu_sync(g); return apu_rd(g, a); }
  return 0xFF;
}

static uint8_t GB_FAST(mem_rd_slow)(Gb *g, uint16_t a) {
  switch (a >> 12) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: {
      uint8_t *pg = rom_page(g, (a < 0x4000 ? g->rom_off0 : g->rom_off1) + a);
      if (!pg) return 0xFF;
      g->rd_map[a >> 12] = pg; /* later reads of this 4 KB region skip the lookup */
      return pg[a & 0xFFF];
    }
    case 8: case 9: return g->vram[a & 0x1FFF];
    case 0xA: case 0xB: return eram_rd(g, a);
    case 0xC: case 0xD: case 0xE: return g->wram[a & 0x1FFF];
    default:
      if (a < 0xFE00) return g->wram[a & 0x1FFF];
      if (a < 0xFEA0) return g->oam[a - 0xFE00];
      if (a < 0xFF00) return 0xFF;
      if (a < 0xFF80) return io_rd(g, a);
      if (a == 0xFFFF) return g->ie_reg;
      return g->hram[a - 0xFF80];
  }
}

/* Fast path: one table lookup for ROM (once its page is mapped), VRAM and WRAM, which is nearly every read. */
static inline uint8_t GB_FAST(mem_rd)(Gb *g, uint16_t a) {
  const uint8_t *p = g->rd_map[a >> 12];
  if (p) return p[a & 0xFFF];
  return mem_rd_slow(g, a);
}

static void joy_changed(Gb *g, uint8_t before) {
  uint8_t nb = 0x0F, na = 0x0F;
  if (!(g->joy_sel & 0x10)) { nb &= (uint8_t)~(before & 0x0F); na &= (uint8_t)~(g->joy_keys & 0x0F); }
  if (!(g->joy_sel & 0x20)) { nb &= (uint8_t)~(before >> 4); na &= (uint8_t)~(g->joy_keys >> 4); }
  if (nb & ~na) g->if_reg |= 0x10;
}

static void GB_FAST(io_wr)(Gb *g, uint16_t a, uint8_t v) {
  switch (a) {
    case 0xFF00: { uint8_t k = g->joy_keys; g->joy_sel = v & 0x30; joy_changed(g, k); return; }
    case 0xFF01: g->sb = v; return;
    case 0xFF02: g->sc = v; if ((v & 0x81) == 0x81) { g->sb = 0xFF; g->sc &= 0x7F; g->if_reg |= 8; } return;
    case 0xFF04:
      if ((g->tac & 4) && (g->div & (1u << (tac_shift[g->tac & 3] - 1)))) tima_inc(g);
      g->div = 0; return;
    case 0xFF05: g->tima = v; g->tima_reload = 0; return;
    case 0xFF06: g->tma = v; return;
    case 0xFF07: g->tac = v & 7; return;
    case 0xFF0F: g->if_reg = v & 0x1F; return;
    case 0xFF40: {
      uint8_t was = g->lcdc; g->lcdc = v;
      if ((was ^ v) & 0x80) {
        g->ly = 0; g->ppu_dot = 0; g->win_line = 0; g->stat_line = 0;
        g->ppu_mode = (v & 0x80) ? 2 : 0;
        g->ppu_pend = 0; ppu_calc_need(g);
        stat_update(g);
      }
      return;
    }
    case 0xFF41: g->stat = v & 0x78; stat_update(g); return;
    case 0xFF42: g->scy = v; return;
    case 0xFF43: g->scx = v; return;
    case 0xFF45: g->lyc = v; stat_update(g); return;
    case 0xFF46: {
      g->dma = v;
      uint16_t src = (uint16_t)((v >= 0xE0 ? v - 0x20 : v) << 8);
      for (int i = 0; i < 0xA0; i++) g->oam[i] = mem_rd(g, (uint16_t)(src + i));
      return;
    }
    case 0xFF47: g->bgp = v; return;
    case 0xFF48: g->obp0 = v; return;
    case 0xFF49: g->obp1 = v; return;
    case 0xFF4A: g->wy = v; return;
    case 0xFF4B: g->wx = v; return;
    default: break;
  }
  if (a >= 0xFF10 && a <= 0xFF3F) { apu_sync(g); apu_wr(g, a, v); }
}

static void GB_FAST(mem_wr)(Gb *g, uint16_t a, uint8_t v) {
  if ((a >> 13) == 6) { g->wram[a & 0x1FFF] = v; return; }
  if ((a >> 13) == 4) { g->vram[a & 0x1FFF] = v; return; }
  switch (a >> 12) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7: mbc_wr(g, a, v); return;
    case 8: case 9: g->vram[a & 0x1FFF] = v; return;
    case 0xA: case 0xB: eram_wr(g, a, v); return;
    case 0xC: case 0xD: case 0xE: g->wram[a & 0x1FFF] = v; return;
    default:
      if (a < 0xFE00) g->wram[a & 0x1FFF] = v;
      else if (a < 0xFEA0) g->oam[a - 0xFE00] = v;
      else if (a < 0xFF00) return;
      else if (a < 0xFF80) io_wr(g, a, v);
      else if (a == 0xFFFF) g->ie_reg = v;
      else g->hram[a - 0xFF80] = v;
  }
}

/* ---- CPU ---- */
#define HL() ((uint16_t)((g->h << 8) | g->l))
#define BCR() ((uint16_t)((g->b << 8) | g->c))
#define DER() ((uint16_t)((g->d << 8) | g->e))
#define AF() ((uint16_t)((g->a << 8) | g->f))
#define SET_HL(v) do { uint16_t v_ = (v); g->h = (uint8_t)(v_ >> 8); g->l = (uint8_t)v_; } while (0)
#define SET_BC(v) do { uint16_t v_ = (v); g->b = (uint8_t)(v_ >> 8); g->c = (uint8_t)v_; } while (0)
#define SET_DE(v) do { uint16_t v_ = (v); g->d = (uint8_t)(v_ >> 8); g->e = (uint8_t)v_; } while (0)

static inline uint8_t GB_FAST(fetch8)(Gb *g) {
  uint8_t v = mem_rd(g, g->pc);
  if (g->halt_bug) g->halt_bug = 0; else g->pc++;
  return v;
}
static inline uint16_t GB_FAST(fetch16)(Gb *g) { uint8_t lo = fetch8(g); return (uint16_t)(lo | (fetch8(g) << 8)); }
static inline void GB_FAST(push16)(Gb *g, uint16_t v) { mem_wr(g, --g->sp, (uint8_t)(v >> 8)); mem_wr(g, --g->sp, (uint8_t)v); }
static inline uint16_t GB_FAST(pop16)(Gb *g) { uint8_t lo = mem_rd(g, g->sp++); return (uint16_t)(lo | (mem_rd(g, g->sp++) << 8)); }

static inline uint8_t GB_FAST(get_r)(Gb *g, int i) { return i == 6 ? mem_rd(g, HL()) : i == 7 ? g->a : (&g->b)[i]; }
static inline void GB_FAST(set_r)(Gb *g, int i, uint8_t v) { if (i == 6) mem_wr(g, HL(), v); else if (i == 7) g->a = v; else (&g->b)[i] = v; }

static void GB_FAST(alu)(Gb *g, int op, uint8_t v) {
  unsigned a = g->a, r, c;
  switch (op) {
    case 0: r = a + v; g->f = (uint8_t)(((r & 0xFF) ? 0 : F_Z) | (((a & 15) + (v & 15)) > 15 ? F_H : 0) | (r > 0xFF ? F_C : 0)); g->a = (uint8_t)r; break;
    case 1: c = (g->f >> 4) & 1; r = a + v + c; g->f = (uint8_t)(((r & 0xFF) ? 0 : F_Z) | (((a & 15) + (v & 15) + c) > 15 ? F_H : 0) | (r > 0xFF ? F_C : 0)); g->a = (uint8_t)r; break;
    case 2: case 7: r = a - v; g->f = (uint8_t)(F_N | ((r & 0xFF) ? 0 : F_Z) | ((a & 15) < (v & 15) ? F_H : 0) | (a < v ? F_C : 0)); if (op == 2) g->a = (uint8_t)r; break;
    case 3: c = (g->f >> 4) & 1; r = a - v - c; g->f = (uint8_t)(F_N | ((r & 0xFF) ? 0 : F_Z) | ((a & 15) < ((v & 15) + c) ? F_H : 0) | (a < (unsigned)v + c ? F_C : 0)); g->a = (uint8_t)r; break;
    case 4: g->a &= v; g->f = (uint8_t)(F_H | (g->a ? 0 : F_Z)); break;
    case 5: g->a ^= v; g->f = g->a ? 0 : F_Z; break;
    default: g->a |= v; g->f = g->a ? 0 : F_Z; break;
  }
}
static inline uint8_t inc8(Gb *g, uint8_t v) { uint8_t r = (uint8_t)(v + 1); g->f = (uint8_t)((g->f & F_C) | (r ? 0 : F_Z) | ((v & 15) == 15 ? F_H : 0)); return r; }
static inline uint8_t dec8(Gb *g, uint8_t v) { uint8_t r = (uint8_t)(v - 1); g->f = (uint8_t)((g->f & F_C) | F_N | (r ? 0 : F_Z) | ((v & 15) == 0 ? F_H : 0)); return r; }
static inline void add_hl(Gb *g, uint16_t v) {
  uint16_t hl = HL(); uint32_t r = (uint32_t)hl + v;
  g->f = (uint8_t)((g->f & F_Z) | ((((hl & 0xFFF) + (v & 0xFFF)) > 0xFFF) ? F_H : 0) | (r > 0xFFFF ? F_C : 0));
  SET_HL((uint16_t)r);
}
static inline uint16_t sp_plus(Gb *g, int8_t e) {
  uint16_t sp = g->sp, r = (uint16_t)(sp + e);
  g->f = (uint8_t)((((sp & 15) + ((uint8_t)e & 15)) > 15 ? F_H : 0) | (((sp & 0xFF) + ((uint8_t)e & 0xFF)) > 0xFF ? F_C : 0));
  return r;
}
static void daa(Gb *g) {
  int a = g->a, f = g->f;
  if (!(f & F_N)) {
    if ((f & F_C) || a > 0x99) { a += 0x60; f |= F_C; }
    if ((f & F_H) || (a & 15) > 9) a += 6;
  } else {
    if (f & F_C) a -= 0x60;
    if (f & F_H) a -= 6;
  }
  g->a = (uint8_t)a;
  g->f = (uint8_t)((f & (F_N | F_C)) | (g->a ? 0 : F_Z));
}

static int GB_FAST(cb_op)(Gb *g) {
  uint8_t op = fetch8(g);
  int r = op & 7, bit = (op >> 3) & 7, cyc = r == 6 ? 4 : 2;
  uint8_t v = get_r(g, r);
  switch (op >> 6) {
    case 0: {
      unsigned c, res;
      switch (bit) {
        case 0: c = v >> 7; res = (v << 1) | c; break;
        case 1: c = v & 1; res = (v >> 1) | (c << 7); break;
        case 2: c = v >> 7; res = (v << 1) | ((g->f >> 4) & 1); break;
        case 3: c = v & 1; res = (v >> 1) | (((g->f >> 4) & 1) << 7); break;
        case 4: c = v >> 7; res = v << 1; break;
        case 5: c = v & 1; res = (v >> 1) | (v & 0x80); break;
        case 6: c = 0; res = (v << 4) | (v >> 4); break;
        default: c = v & 1; res = v >> 1; break;
      }
      res &= 0xFF;
      g->f = (uint8_t)((res ? 0 : F_Z) | (c ? F_C : 0));
      set_r(g, r, (uint8_t)res);
    } break;
    case 1: g->f = (uint8_t)((g->f & F_C) | F_H | (((v >> bit) & 1) ? 0 : F_Z)); if (r == 6) cyc = 3; break;
    case 2: set_r(g, r, (uint8_t)(v & ~(1 << bit))); break;
    default: set_r(g, r, (uint8_t)(v | (1 << bit))); break;
  }
  return cyc;
}

/* M-cycles of every base opcode (taken branches add their extra below) */
static const uint8_t op_m[256] = {
  1,3,2,2,1,1,2,1,5,2,2,2,1,1,2,1,  1,3,2,2,1,1,2,1,3,2,2,2,1,1,2,1,
  2,3,2,2,1,1,2,1,2,2,2,2,1,1,2,1,  2,3,2,2,3,3,3,1,2,2,2,2,1,1,2,1,
  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,
  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,  2,2,2,2,2,2,1,2,1,1,1,1,1,1,2,1,
  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,
  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,  1,1,1,1,1,1,2,1,1,1,1,1,1,1,2,1,
  2,3,3,4,3,4,2,4,2,4,3,1,3,6,2,4,  2,3,3,0,3,4,2,4,2,4,3,0,3,0,2,4,
  3,3,2,0,0,4,2,4,4,1,4,0,0,0,2,4,  3,3,2,1,0,4,2,4,3,2,4,1,0,0,2,4,
};

static int GB_FAST(cpu_exec)(Gb *g, uint8_t en) { /* en: the previous instruction was EI */
  uint8_t op = fetch8(g);
  int cyc = op_m[op] * 4;
  if (op >= 0x40 && op < 0xC0) {
    if (op < 0x80) {
      if (op == 0x76) { /* HALT */
        if (g->if_reg & g->ie_reg & 0x1F) {
          if (en) g->pc--;                   /* EI; HALT: the interrupt is taken right after, and returns to this HALT */
          else if (!g->ime) g->halt_bug = 1; /* the next byte is read twice */
        } else g->halted = 1;
      } else set_r(g, (op >> 3) & 7, get_r(g, op & 7));
    } else alu(g, (op >> 3) & 7, get_r(g, op & 7));
    return cyc;
  }
  switch (op) {
    case 0x00: case 0x10: if (op == 0x10) fetch8(g); break;
    case 0x01: SET_BC(fetch16(g)); break;
    case 0x11: SET_DE(fetch16(g)); break;
    case 0x21: SET_HL(fetch16(g)); break;
    case 0x31: g->sp = fetch16(g); break;
    case 0x02: mem_wr(g, BCR(), g->a); break;
    case 0x12: mem_wr(g, DER(), g->a); break;
    case 0x22: { uint16_t hl = HL(); mem_wr(g, hl, g->a); SET_HL((uint16_t)(hl + 1)); } break;
    case 0x32: { uint16_t hl = HL(); mem_wr(g, hl, g->a); SET_HL((uint16_t)(hl - 1)); } break;
    case 0x0A: g->a = mem_rd(g, BCR()); break;
    case 0x1A: g->a = mem_rd(g, DER()); break;
    case 0x2A: { uint16_t hl = HL(); g->a = mem_rd(g, hl); SET_HL((uint16_t)(hl + 1)); } break;
    case 0x3A: { uint16_t hl = HL(); g->a = mem_rd(g, hl); SET_HL((uint16_t)(hl - 1)); } break;
    case 0x03: SET_BC((uint16_t)(BCR() + 1)); break;
    case 0x13: SET_DE((uint16_t)(DER() + 1)); break;
    case 0x23: SET_HL((uint16_t)(HL() + 1)); break;
    case 0x33: g->sp++; break;
    case 0x0B: SET_BC((uint16_t)(BCR() - 1)); break;
    case 0x1B: SET_DE((uint16_t)(DER() - 1)); break;
    case 0x2B: SET_HL((uint16_t)(HL() - 1)); break;
    case 0x3B: g->sp--; break;
    case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
      int r = (op >> 3) & 7; set_r(g, r, inc8(g, get_r(g, r))); } break;
    case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
      int r = (op >> 3) & 7; set_r(g, r, dec8(g, get_r(g, r))); } break;
    case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E:
      set_r(g, (op >> 3) & 7, fetch8(g)); break;
    case 0x07: { uint8_t c = g->a >> 7; g->a = (uint8_t)((g->a << 1) | c); g->f = c ? F_C : 0; } break;
    case 0x0F: { uint8_t c = g->a & 1; g->a = (uint8_t)((g->a >> 1) | (c << 7)); g->f = c ? F_C : 0; } break;
    case 0x17: { uint8_t c = g->a >> 7; g->a = (uint8_t)((g->a << 1) | ((g->f >> 4) & 1)); g->f = c ? F_C : 0; } break;
    case 0x1F: { uint8_t c = g->a & 1; g->a = (uint8_t)((g->a >> 1) | (((g->f >> 4) & 1) << 7)); g->f = c ? F_C : 0; } break;
    case 0x08: { uint16_t a = fetch16(g); mem_wr(g, a, (uint8_t)g->sp); mem_wr(g, (uint16_t)(a + 1), (uint8_t)(g->sp >> 8)); } break;
    case 0x09: add_hl(g, BCR()); break;
    case 0x19: add_hl(g, DER()); break;
    case 0x29: add_hl(g, HL()); break;
    case 0x39: add_hl(g, g->sp); break;
    case 0x18: { int8_t e = (int8_t)fetch8(g); g->pc = (uint16_t)(g->pc + e); } break;
    case 0x20: case 0x28: case 0x30: case 0x38: {
      int8_t e = (int8_t)fetch8(g);
      bool t = op == 0x20 ? !(g->f & F_Z) : op == 0x28 ? (g->f & F_Z) : op == 0x30 ? !(g->f & F_C) : (g->f & F_C);
      if (t) { g->pc = (uint16_t)(g->pc + e); cyc += 4; }
    } break;
    case 0x27: daa(g); break;
    case 0x2F: g->a = (uint8_t)~g->a; g->f |= F_N | F_H; break;
    case 0x37: g->f = (uint8_t)((g->f & F_Z) | F_C); break;
    case 0x3F: g->f = (uint8_t)((g->f & F_Z) | ((g->f & F_C) ? 0 : F_C)); break;
    case 0xC0: case 0xC8: case 0xD0: case 0xD8: {
      bool t = op == 0xC0 ? !(g->f & F_Z) : op == 0xC8 ? (g->f & F_Z) : op == 0xD0 ? !(g->f & F_C) : (g->f & F_C);
      if (t) { g->pc = pop16(g); cyc += 12; }
    } break;
    case 0xC9: g->pc = pop16(g); break;
    case 0xD9: g->pc = pop16(g); g->ime = 1; break;
    case 0xC1: SET_BC(pop16(g)); break;
    case 0xD1: SET_DE(pop16(g)); break;
    case 0xE1: SET_HL(pop16(g)); break;
    case 0xF1: { uint16_t v = pop16(g); g->a = (uint8_t)(v >> 8); g->f = (uint8_t)(v & 0xF0); } break;
    case 0xC5: push16(g, BCR()); break;
    case 0xD5: push16(g, DER()); break;
    case 0xE5: push16(g, HL()); break;
    case 0xF5: push16(g, AF()); break;
    case 0xC2: case 0xCA: case 0xD2: case 0xDA: {
      uint16_t a = fetch16(g);
      bool t = op == 0xC2 ? !(g->f & F_Z) : op == 0xCA ? (g->f & F_Z) : op == 0xD2 ? !(g->f & F_C) : (g->f & F_C);
      if (t) { g->pc = a; cyc += 4; }
    } break;
    case 0xC3: g->pc = fetch16(g); break;
    case 0xE9: g->pc = HL(); break;
    case 0xC4: case 0xCC: case 0xD4: case 0xDC: {
      uint16_t a = fetch16(g);
      bool t = op == 0xC4 ? !(g->f & F_Z) : op == 0xCC ? (g->f & F_Z) : op == 0xD4 ? !(g->f & F_C) : (g->f & F_C);
      if (t) { push16(g, g->pc); g->pc = a; cyc += 12; }
    } break;
    case 0xCD: { uint16_t a = fetch16(g); push16(g, g->pc); g->pc = a; } break;
    case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
      push16(g, g->pc); g->pc = op & 0x38; break;
    case 0xC6: alu(g, 0, fetch8(g)); break;
    case 0xCE: alu(g, 1, fetch8(g)); break;
    case 0xD6: alu(g, 2, fetch8(g)); break;
    case 0xDE: alu(g, 3, fetch8(g)); break;
    case 0xE6: alu(g, 4, fetch8(g)); break;
    case 0xEE: alu(g, 5, fetch8(g)); break;
    case 0xF6: alu(g, 6, fetch8(g)); break;
    case 0xFE: alu(g, 7, fetch8(g)); break;
    case 0xCB: cyc = cb_op(g) * 4; break;
    case 0xE0: mem_wr(g, (uint16_t)(0xFF00 | fetch8(g)), g->a); break;
    case 0xF0: g->a = mem_rd(g, (uint16_t)(0xFF00 | fetch8(g))); break;
    case 0xE2: mem_wr(g, (uint16_t)(0xFF00 | g->c), g->a); break;
    case 0xF2: g->a = mem_rd(g, (uint16_t)(0xFF00 | g->c)); break;
    case 0xEA: mem_wr(g, fetch16(g), g->a); break;
    case 0xFA: g->a = mem_rd(g, fetch16(g)); break;
    case 0xE8: g->sp = sp_plus(g, (int8_t)fetch8(g)); break;
    case 0xF8: SET_HL(sp_plus(g, (int8_t)fetch8(g))); break;
    case 0xF9: g->sp = HL(); break;
    case 0xF3: g->ime = 0; g->ime_pending = 0; break;
    case 0xFB: g->ime_pending = 1; break;
    default: cyc = 4; break;
  }
  return cyc;
}

static int GB_FAST(cpu_step)(Gb *g) {
  uint8_t pend = g->if_reg & g->ie_reg & 0x1F;
  if (g->halted) {
    if (!pend) return 4;
    g->halted = 0;
  }
  if (g->ime && pend) {
    int bit = __builtin_ctz(pend);
    g->ime = 0; g->ime_pending = 0;
    g->if_reg &= (uint8_t)~(1 << bit);
    push16(g, g->pc);
    g->pc = (uint16_t)(0x40 + bit * 8);
    return 20;
  }
  uint8_t en = g->ime_pending;
  g->ime_pending = 0;
  int c = cpu_exec(g, en);
  if (en) g->ime = 1;
  return c;
}

void GB_FAST(gb_frame)(Gb *g) {
  g->cycles_left += GB_CYCLES_FRAME;
  while (g->cycles_left > 0) {
    int c = cpu_step(g);
    g->cycles_left -= c;
    timer_step(g, c);
    /* PPU only has work at a mode/line boundary; the APU and RTC are batched (the APU is synced on any NRxx access) */
    g->ppu_pend += c;
    if (g->ppu_pend >= g->ppu_need) { int n = g->ppu_pend; g->ppu_pend = 0; ppu_step(g, n); }
    g->apu_pend += c;
    if (g->apu_pend >= 512) {
      int n = g->apu_pend; g->apu_pend = 0;
      apu_run(g, n);
      if (g->has_rtc) { g->rtc_sub += (uint32_t)n; if (g->rtc_sub >= 4194304u) { g->rtc_sub -= 4194304u; rtc_tick(g); } }
    }
  }
  /* settle everything so that state saves / the next frame start clean */
  if (g->ppu_pend) { int n = g->ppu_pend; g->ppu_pend = 0; ppu_step(g, n); }
  if (g->apu_pend) {
    int n = g->apu_pend; g->apu_pend = 0;
    apu_run(g, n);
    if (g->has_rtc) { g->rtc_sub += (uint32_t)n; if (g->rtc_sub >= 4194304u) { g->rtc_sub -= 4194304u; rtc_tick(g); } }
  }
}

/* ---- setup ---- */
static uint32_t fnv(const uint8_t *p, int n, uint32_t h) { while (n--) h = (h ^ *p++) * 16777619u; return h; }
static const uint32_t ram_sizes[6] = {0, 2048, 8192, 32768, 131072, 65536};

uint32_t gb_alloc_size(const uint8_t *hdr, uint32_t rom_size, const char **why) {
  static char msg[32];
  const char *w = NULL;
  uint8_t type = hdr[0x147];
  if (rom_size < 0x150) w = "ROM TOO SMALL";
  else if (rom_size > 8u * 1024 * 1024) w = "ROM OVER 8 MB";
  else if (hdr[0x143] == 0xC0) w = "GAME BOY COLOR ONLY";
  else {
    switch (type) {
      case 0x00: case 0x01: case 0x02: case 0x03: case 0x05: case 0x06: case 0x08: case 0x09:
      case 0x0F: case 0x10: case 0x11: case 0x12: case 0x13:
      case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: break;
      default: { static const char hx[] = "0123456789ABCDEF"; memcpy(msg, "MAPPER 0X.. NOT SUPPORTED", 26); msg[9] = hx[type >> 4]; msg[10] = hx[type & 15]; w = msg; }
    }
  }
  uint32_t ram = 0;
  if (!w) {
    if (type == 0x05 || type == 0x06) ram = 512;
    else ram = hdr[0x149] < 6 ? ram_sizes[hdr[0x149]] : 0;
    if (ram > 32768) w = "CART RAM OVER 32 KB";
  }
  if (why) *why = w;
  return w ? 0 : (uint32_t)sizeof(Gb) + ram;
}

const char *gb_mapper_name(const Gb *g) {
  static const char *const n[] = {"ROM ONLY", "MBC1", "MBC2", "MBC3", "MBC5"};
  return n[g->mbc];
}

static void sync_rtc_out(Gb *g) { if (g->has_rtc) { memcpy(g->rtc_save, g->rtc, 5); memcpy(g->rtc_save + 5, g->rtc_lat, 5); } }
static void sync_rtc_in(Gb *g) { if (g->has_rtc) { memcpy(g->rtc, g->rtc_save, 5); memcpy(g->rtc_lat, g->rtc_save + 5, 5); } }

const char *gb_init(Gb *g, GbReadFn rd, void *ctx, uint32_t rom_size, uint8_t *pool, int pool_pages) {
  uint8_t hdr[0x150];
  if (rd(ctx, 0, hdr, sizeof hdr) != sizeof hdr) return "CANNOT READ ROM";
  const char *why = NULL;
  uint32_t need = gb_alloc_size(hdr, rom_size, &why);
  if (!need) return why;
  uint32_t ram = need - (uint32_t)sizeof(Gb);
  if (pool_pages < 4) return "NOT ENOUGH MEMORY";
  if (pool_pages > GB_MAX_POOL) pool_pages = GB_MAX_POOL;
  memset(g, 0, need);
  g->read_rom = rd; g->read_ctx = ctx; g->rom_size = rom_size;
  g->pool = pool; g->npool = pool_pages;
  memset(g->slot_of, 0xFF, sizeof g->slot_of);
  for (int i = 0; i < GB_MAX_POOL; i++) g->page_in[i] = -1;
  g->rd_map[8] = g->vram; g->rd_map[9] = g->vram + 0x1000;
  g->rd_map[0xC] = g->wram; g->rd_map[0xD] = g->wram + 0x1000; g->rd_map[0xE] = g->wram; /* E000-EFFF echoes C000-CFFF */
  uint8_t type = hdr[0x147];
  g->mbc = (type == 0) || type == 8 || type == 9 ? MBC_NONE : type <= 3 ? MBC_1 : type <= 6 ? MBC_2 : type <= 0x13 ? MBC_3 : MBC_5;
  g->has_battery = type == 3 || type == 6 || type == 9 || type == 0x0F || type == 0x10 || type == 0x13 || type == 0x1B || type == 0x1E;
  g->has_rtc = type == 0x0F || type == 0x10;
  g->ram_size = ram;
  uint32_t nb = 2;
  while (nb * 16384 < rom_size) nb <<= 1;
  g->rom_banks = nb;
  for (int i = 0; i < 16; i++) { uint8_t ch = hdr[0x134 + i]; g->title[i] = (ch >= 32 && ch < 127) ? ch : 0; }
  g->title[16] = 0;
  g->sig = fnv(hdr + 0x134, 0x1C, 0x811C9DC5u) ^ (rom_size * 2654435761u) ^ 0x47423031u;
  gb_reset(g);
  static const uint16_t def[4] = {0xFFFF, 0xAD55, 0x52AA, 0x0000};
  gb_set_palette(g, def);
  return NULL;
}

void gb_reset(Gb *g) {
  sync_rtc_out(g);
  uint8_t mbc = g->mbc;
  memset(&g->sig + 1, 0, (size_t)((uint8_t *)g->rtc_save - (uint8_t *)(&g->sig + 1))); /* everything but sig, battery RAM, rtc_save */
  sync_rtc_in(g);
  g->mbc = mbc;
  g->a = 0x01; g->f = 0xB0; g->b = 0x00; g->c = 0x13; g->d = 0x00; g->e = 0xD8; g->h = 0x01; g->l = 0x4D;
  g->sp = 0xFFFE; g->pc = 0x0100;
  g->rom_bank = 1; g->mbc_ram_en = 0;
  g->div = 0xABCC; g->tac = 0; g->tima_reload = 0;
  g->joy_sel = 0x30; g->sc = 0x7E;
  g->lcdc = 0x91; g->stat = 0; g->ppu_mode = 2; g->ly = 0; g->ppu_dot = 0; g->bgp = 0xFC; g->obp0 = 0xFF; g->obp1 = 0xFF;
  g->if_reg = 0x01; g->ie_reg = 0;
  g->apu_on = 1; g->nr[0x14] = 0x77; g->nr[0x15] = 0xF3; g->nr[0x01] = 0xBF; g->nr[0x02] = 0xF3; g->nr[0x04] = 0xBF;
  g->ch_vol[0] = 15; g->ch_env_ctr[0] = 3; g->lfsr = 0x7FFF;
  g->hp = 0; g->a_acc = 0; g->cycles_left = 0; g->ppu_pend = 0; g->apu_pend = 0;
  mbc_update(g);
  ppu_calc_need(g);
}

void gb_set_keys(Gb *g, uint8_t keys) { uint8_t before = g->joy_keys; g->joy_keys = keys; joy_changed(g, before); }
void gb_set_target(Gb *g, uint16_t *dst, int stride, int rows) { g->dst = dst; g->dst_stride = stride; g->dst_rows = rows > GB_H ? GB_H : rows < 1 ? 1 : rows; }
void gb_set_palette(Gb *g, const uint16_t s[4]) { for (int i = 0; i < 3; i++) for (int k = 0; k < 4; k++) g->pal[i][k] = s[k]; }
void gb_set_audio(Gb *g, int16_t *buf, uint32_t cap) { g->aout = buf; g->aout_cap = cap; g->aout_n = 0; }
uint32_t gb_audio_count(const Gb *g) { return g->aout_n; }
void gb_audio_reset(Gb *g) { g->aout_n = 0; }

void gb_save_prepare(Gb *g) { sync_rtc_out(g); }
uint8_t *gb_save_ptr(Gb *g) { return g->has_rtc ? g->rtc_save : g->eram; }
uint32_t gb_save_size(const Gb *g) { return g->has_battery ? g->ram_size + (g->has_rtc ? 16 : 0) : 0; }
void gb_save_loaded(Gb *g) { sync_rtc_in(g); }

uint8_t *gb_state_ptr(Gb *g) { return (uint8_t *)&g->sig; }
uint32_t gb_state_size(const Gb *g) { return (uint32_t)(offsetof(Gb, eram) - offsetof(Gb, sig)) + g->ram_size; }
uint32_t gb_state_sig(const Gb *g) { return g->sig; }
void gb_state_loaded(Gb *g) { mbc_update(g); g->hp = 0; g->a_acc = 0; g->cycles_left = 0; g->ppu_pend = 0; g->apu_pend = 0; ppu_calc_need(g); }