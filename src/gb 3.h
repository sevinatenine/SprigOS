/* Game Boy (DMG) emulator core. Pure C, no Pico SDK calls (apart from an optional RAM-function attribute),
 * so it also builds on a PC for tests (tests/gb_test.c).
 *
 * Memory plan (RP2040 has 264 KB):
 *   - the ROM is NOT loaded into RAM: it is streamed from the SD card through a pool of 4 KB pages (LRU);
 *     the host supplies the reader (GbReadFn)
 *   - VRAM 8 KB + WRAM 8 KB + OAM/HRAM < 1 KB + cartridge RAM (0 / 2 / 8 / 32 KB, only what the cart has)
 *   - audio: the 4 channels are mixed to mono 16-bit at GB_AUDIO_RATE and handed to the host in a buffer
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define GB_W 160
#define GB_H 144
#define GB_CYCLES_FRAME 70224
#define GB_AUDIO_RATE 22050
#define GB_PAGE_SHIFT 12
#define GB_PAGE_SIZE (1u << GB_PAGE_SHIFT)
#define GB_MAX_ROM_PAGES 2048 /* 8 MB, the biggest licensed DMG cartridge */
#define GB_MAX_POOL 64        /* pages the pool can hold (256 KB) */

/* joypad bits (1 = pressed) */
enum { GBK_RIGHT = 1, GBK_LEFT = 2, GBK_UP = 4, GBK_DOWN = 8, GBK_A = 16, GBK_B = 32, GBK_SELECT = 64, GBK_START = 128 };

/* reads `len` bytes of the ROM at byte offset `off` into `dst`; returns bytes read */
typedef uint32_t (*GbReadFn)(void *ctx, uint32_t off, uint8_t *dst, uint32_t len);

typedef struct {
  /* ================= not part of a save state ================= */
  uint32_t rom_size, ram_size, rom_banks, rom_off0, rom_off1;
  bool has_battery, has_rtc, ram_dirty, rom_fail;
  uint8_t title[17];
  GbReadFn read_rom; void *read_ctx;
  uint8_t *pool; int npool;
  uint8_t slot_of[GB_MAX_ROM_PAGES]; /* 0xFF = not cached */
  int16_t page_in[GB_MAX_POOL];      /* pool slot -> rom page, -1 = free */
  uint32_t page_use[GB_MAX_POOL];
  uint32_t use_tick, page_loads;
  uint16_t *dst; int dst_stride, dst_rows;
  uint16_t pal[3][4];                /* BGP / OBP0 / OBP1: shade -> RGB565 */
  uint8_t line_bg[GB_W];
  int cycles_left;
  int16_t *aout; uint32_t aout_cap, aout_n, a_acc, a_count;
  int32_t hp;
  uint8_t *rd_map[16];               /* fast read map: 4 KB region -> base pointer, NULL = slow path (see mem_rd) */
  int ppu_pend, ppu_need, apu_pend;  /* cycles not yet given to the PPU / APU; PPU runs when ppu_pend >= ppu_need */

  /* ================= save state: everything from `sig` to the end of eram[] ================= */
  uint32_t sig;
  uint8_t a, f, b, c, d, e, h, l;   /* keep this order: B..L are indexed as (&b)[i] */
  uint16_t sp, pc;
  uint8_t ime, ime_pending, halted, halt_bug;
  uint8_t if_reg, ie_reg;
  uint8_t mbc, mbc_ram_en, mbc_mode, rtc_latch;
  uint16_t rom_bank, ram_bank;
  uint8_t rtc[5], rtc_lat[5];
  uint32_t rtc_sub;
  uint16_t div;
  uint8_t tima, tma, tac;
  int32_t tima_reload;
  uint8_t joy_sel, joy_keys, sb, sc;
  uint8_t lcdc, stat, scy, scx, ly, lyc, bgp, obp0, obp1, wy, wx, dma;
  uint8_t win_line, stat_line;
  uint8_t ppu_mode;
  uint32_t ppu_dot;
  uint8_t nr[0x30];                  /* index = addr - 0xFF10 */
  uint8_t apu_on;
  uint8_t ch_on[4], ch_vol[4], ch_env_ctr[4], duty_pos[2];
  uint16_t ch_len[4];
  uint32_t ch_phase[4];
  uint8_t sweep_ctr, sweep_en, wave_pos, fs_step;
  uint16_t sweep_shadow, lfsr;
  uint32_t fs_ctr;
  uint8_t vram[0x2000], wram[0x2000], oam[0xA0], hram[0x80];
  uint8_t rtc_save[16];              /* battery file = rtc_save + eram when the cart has a clock, else just eram */
  uint8_t eram[];                    /* ram_size bytes */
} Gb;

#ifdef __cplusplus
extern "C" {
#endif
uint32_t gb_alloc_size(const uint8_t *hdr, uint32_t rom_size, const char **why);
const char *gb_init(Gb *g, GbReadFn rd, void *ctx, uint32_t rom_size, uint8_t *pool, int pool_pages);
void gb_reset(Gb *g);
void gb_frame(Gb *g);
void gb_set_keys(Gb *g, uint8_t keys);
void gb_set_target(Gb *g, uint16_t *dst, int stride, int rows);
void gb_set_palette(Gb *g, const uint16_t shades[4]); /* lightest .. darkest */
void gb_set_audio(Gb *g, int16_t *buf, uint32_t cap);
uint32_t gb_audio_count(const Gb *g);
void gb_audio_reset(Gb *g);
void gb_save_prepare(Gb *g);
uint8_t *gb_save_ptr(Gb *g);
uint32_t gb_save_size(const Gb *g); /* 0 = the cart has no battery */
void gb_save_loaded(Gb *g);
uint8_t *gb_state_ptr(Gb *g);
uint32_t gb_state_size(const Gb *g);
uint32_t gb_state_sig(const Gb *g);
void gb_state_loaded(Gb *g);
const char *gb_mapper_name(const Gb *g);
#ifdef __cplusplus
}
#endif
