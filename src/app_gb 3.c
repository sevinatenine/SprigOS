/* GAME BOY: plays .gb / .gbc (DMG-compatible) ROMs from the SD card with the core in gb.c.
 *
 * Buttons:  W/A/S/D = D-pad   L = A   K = B   I = START   J = SELECT
 * Hold I+J (START+SELECT) = pause menu: resume, save/load state, reset, palette, volume, quit.
 * Cartridge saves (battery RAM, and the clock of MBC3 carts) go to NAME.SAV next to the ROM: loaded on start,
 * written ~3 s after the game changed its save RAM and when you quit. Save states are NAME.SS0.
 * (NAME = the first 5 letters/digits of the ROM name + 3 hex digits of its full name, since only 8.3 names are written.)
 * The global volume/exit chords are off while playing (W+I, S+K and A+J are ordinary game input); use the menu.
 *
 * Speed: the core runs two Game Boy frames per 30 fps screen frame (59.7 Hz game speed) and draws every second one.
 * The picture is sent by DMA (gfx_flush_start) while the next, undrawn Game Boy frame is emulated, so the ~13 ms SPI
 * transfer costs nothing. Anything that draws into fb (menu, overlays) must gfx_flush_wait() first.
 * 125 MHz is enough for most games; if one is slow, turn SETTINGS > CPU SPEED on (200 MHz). */
#include "sprig.h"
#include "fs.h"
#include "gb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "pico/stdlib.h"
extern char __StackLimit, __bss_end__; /* heap runs from __bss_end__ up to __StackLimit */

/* GB_DEBUG 1: show launch stages on screen (the last one shown is where a freeze happened) and, for the first
 * seconds of play, a heartbeat square + milliseconds per screen frame. Set to 0 once everything runs. */
#define GB_DEBUG 1

#define POOL_PAGES 24 /* 4 KB each: ROM pages cached in RAM (tries fewer if the heap is short) */
#define ABUF 800

static const struct { const char *name; uint16_t c[4]; } pals[] = {
  {"GREEN", {RGB(224, 248, 208), RGB(136, 192, 112), RGB(52, 104, 86), RGB(8, 24, 32)}},
  {"DMG",   {RGB(155, 188, 15),  RGB(120, 156, 26),  RGB(48, 98, 48),  RGB(15, 56, 15)}},
  {"GRAY",  {RGB(255, 255, 255), RGB(170, 170, 170), RGB(85, 85, 85),   RGB(0, 0, 0)}},
  {"AMBER", {RGB(255, 224, 160), RGB(220, 150, 50),  RGB(130, 70, 20),  RGB(30, 12, 4)}},
};
#define NPAL ((int)(sizeof pals / sizeof pals[0]))

#if GB_DEBUG
static void stage(const char *what) {
  gfx_clear(C_BG);
  gfx_text(6, 40, "GAME BOY", C_ACC2);
  gfx_text(6, 54, what, C_FG);
  gfx_flush(); /* push it now: a hang right after this call leaves this text on the screen */
}
#else
#define stage(x) ((void)0)
#endif

static uint32_t rom_read(void *ctx, uint32_t off, uint8_t *dst, uint32_t len) { return fs_read((const FsEntry *)ctx, off, dst, len); }

/* "NAME.EXT" 8.3 file name for this ROM's save files */
static void side_name(const FsEntry *e, const char *ext, char out[13]) {
  uint32_t h = 2166136261u; int n = 0;
  for (const char *p = e->name; *p; p++) h = (h ^ (uint8_t)((*p >= 'a' && *p <= 'z') ? *p - 32 : *p)) * 16777619u;
  for (const char *p = e->name; *p && *p != '.' && n < 5; p++) {
    char c = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[n++] = c;
  }
  while (n < 5) out[n++] = '_';
  snprintf(out + 5, 8, "%03X.%s", (unsigned)(h & 0xFFF), ext);
}

static bool side_load(const FsEntry *rom, const char *nm, void *dst, uint32_t len) {
  FsEntry f;
  fs_use(rom->dev);
  return fs_find(rom->parent, nm, &f) && f.size == len && fs_read(&f, 0, dst, len) == len;
}
static bool side_save(const FsEntry *rom, const char *nm, const void *src, uint32_t len) {
  if (os_usb_linked()) return false; /* a computer has the card mounted: don't write behind its back */
  fs_use(rom->dev);
  return fs_write_file(rom->parent, nm, src, len);
}

static bool state_load(Gb *g, const FsEntry *rom) {
  char nm[13]; FsEntry f; uint32_t sig;
  side_name(rom, "SS0", nm);
  fs_use(rom->dev);
  if (!fs_find(rom->parent, nm, &f) || f.size != gb_state_size(g)) return false;
  if (fs_read(&f, 0, &sig, 4) != 4 || sig != gb_state_sig(g)) return false;
  if (fs_read(&f, 0, gb_state_ptr(g), f.size) != f.size) { gb_reset(g); return false; }
  gb_state_loaded(g);
  return true;
}

static const char *const menu_items[] = {"RESUME", "SAVE STATE", "LOAD STATE", "RESET", "PALETTE", "VOLUME", "QUIT"};
#define NMENU 7

static void draw_menu(int sel, int pal, const char *msg) {
  gfx_rect(18, 12, 124, 104, C_BG); gfx_box(18, 12, 124, 104, C_ACC); gfx_box(19, 13, 122, 102, C_PANEL);
  gfx_text(26, 18, "PAUSED", C_ACC2);
  for (int i = 0; i < NMENU; i++) {
    char b[24];
    if (i == 4) snprintf(b, sizeof b, "PALETTE  %s", pals[pal].name);
    else if (i == 5) snprintf(b, sizeof b, "VOLUME   %d/10", audio_get_volume());
    else snprintf(b, sizeof b, "%s", menu_items[i]);
    if (i == sel) gfx_rect(22, 29 + i * 10, 116, 10, C_SEL);
    gfx_text(26, 31 + i * 10, b, i == sel ? C_FG : C_DIM);
  }
  gfx_text(26, 102, msg[0] ? msg : "L OK  K BACK  A/D CHANGE", msg[0] ? C_GOOD : C_DIM);
}

const char *gb_run_file(const FsEntry *e) {
  static FsEntry rom;
  static int16_t abuf[ABUF];
  uint8_t hdr[0x150];
  stage("1 READ HEADER");
  if (e->size < 0x150 || fs_read(e, 0, hdr, sizeof hdr) != sizeof hdr) return "NOT A GAME BOY ROM";
  const char *why = NULL;
  uint32_t need = gb_alloc_size(hdr, e->size, &why);
  if (!need) return why;
  rom = *e;
  stage("2 ALLOC CORE");
  Gb *g = malloc(need);
  if (!g) return "OUT OF MEMORY";
  /* Measure the free heap first and size the ROM cache to fit (with a margin), instead of blindly asking malloc for
   * 96 KB: with the JS engine linked there is not much RAM left, and a failed/oversized request hung here. */
  int heap_free = (int)(&__StackLimit - &__bss_end__) - (int)mallinfo().uordblks;
  int pages = (heap_free - 4 * 1024) / (int)GB_PAGE_SIZE;
  if (pages > POOL_PAGES) pages = POOL_PAGES;
#if GB_DEBUG
  { char b[28]; snprintf(b, sizeof b, "3 HEAP %dK POOL %d", heap_free / 1024, pages < 0 ? 0 : pages); stage(b); }
#endif
  if (pages < 4) { free(g); return "NOT ENOUGH RAM"; }
  uint8_t *pool = malloc((size_t)pages * GB_PAGE_SIZE);
  if (!pool) { free(g); return "OUT OF MEMORY"; }
  stage("4 INIT CPU");
  const char *err = gb_init(g, rom_read, &rom, e->size, pool, pages);
  if (err) { free(pool); free(g); return err; }

  stage("5 LOAD SAVE");
  char sav[13]; side_name(&rom, "SAV", sav);
  uint32_t savsz = gb_save_size(g);
  if (savsz && side_load(&rom, sav, gb_save_ptr(g), savsz)) gb_save_loaded(g);

  int pal = 0, sel = 0, msg_t = 0; bool menu = false;
  char msg[24] = "";
  uint32_t dirty_at = 0;
  gb_set_palette(g, pals[pal].c);
  os_chords(false);
  audio_stop();

  stage("6 STARTING");
  uint32_t dbg_n = 0, dbg_us = 0;
  bool inflight = false; /* the previous iteration started a DMA flush of fb that os_frame_ex(false) did not wait for */
  while (os_frame_ex(!inflight)) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    uint8_t both = BM(B_I) | BM(B_J);
    if (!menu && (held & both) == both && (pressed & both)) { menu = true; sel = 0; msg[0] = 0; gb_set_keys(g, 0); audio_ring_clear(); }

    if (menu) {
      gfx_flush_wait(); inflight = false; /* the menu draws into fb */
      if ((pressed & BM(B_W)) && sel > 0) sel--;
      if ((pressed & BM(B_S)) && sel < NMENU - 1) sel++;
      int d = ((pressed & BM(B_D)) ? 1 : 0) - ((pressed & BM(B_A)) ? 1 : 0);
      if (d && sel == 4) { pal = (pal + d + NPAL) % NPAL; gb_set_palette(g, pals[pal].c); }
      if (d && sel == 5) audio_set_volume(audio_get_volume() + d);
      if (pressed & BM(B_K)) menu = false;
      if (pressed & BM(B_L)) {
        msg[0] = 0;
        switch (sel) {
          case 0: menu = false; break;
          case 1:
            if (g->ram_dirty && savsz) { gb_save_prepare(g); if (side_save(&rom, sav, gb_save_ptr(g), savsz)) g->ram_dirty = false; }
            { char nm[13]; side_name(&rom, "SS0", nm);
              snprintf(msg, sizeof msg, "%s", side_save(&rom, nm, gb_state_ptr(g), gb_state_size(g)) ? "STATE SAVED" : os_usb_linked() ? "USB LINKED: NOT SAVED" : "SAVE FAILED"); }
            break;
          case 2:
            if (state_load(g, &rom)) { menu = false; msg_t = 45; snprintf(msg, sizeof msg, "STATE LOADED"); }
            else snprintf(msg, sizeof msg, "NO STATE FOR THIS GAME");
            break;
          case 3: gb_reset(g); menu = false; break;
          case 6: goto quit;
          default: break;
        }
      }
      if (!menu) { gb_set_keys(g, 0); audio_ring_clear(); }
      draw_menu(sel, pal, msg);
      continue;
    }

    uint8_t k = 0;
    if (held & BM(B_D)) k |= GBK_RIGHT;
    if (held & BM(B_A)) k |= GBK_LEFT;
    if (held & BM(B_W)) k |= GBK_UP;
    if (held & BM(B_S)) k |= GBK_DOWN;
    if (held & BM(B_L)) k |= GBK_A;
    if (held & BM(B_K)) k |= GBK_B;
    if (held & BM(B_I)) k |= GBK_START;
    if (held & BM(B_J)) k |= GBK_SELECT;
    gb_set_keys(g, k);

    gb_set_audio(g, abuf, ABUF);
#if GB_DEBUG
    uint32_t t0 = time_us_32();
#endif
    gb_set_target(g, NULL, SW, 128);
    gb_frame(g);          /* undrawn frame: runs while the previous picture is still going out over DMA */
    gfx_flush_wait();     /* fb is free again; the drawn frame writes into it */
    gb_set_target(g, fb, SW, 128); /* only every second frame is drawn */
    gb_frame(g);
#if GB_DEBUG
    if (dbg_n < 300) { /* first ~10 s: heartbeat square (alternates red/green) + average ms per screen frame */
      dbg_n++; dbg_us += time_us_32() - t0;
      gfx_rect(0, 0, 6, 6, (dbg_n & 1) ? RGB(255, 0, 0) : RGB(0, 255, 0));
      char b[24]; snprintf(b, sizeof b, "%u MS/FR", (unsigned)(dbg_us / dbg_n / 1000));
      gfx_rect(8, 0, 6 * 9, 8, C_BG); gfx_text(8, 0, b, C_ACC2);
    }
#endif
    uint32_t n = gb_audio_count(g), space = audio_ring_space();
    if (n && space > 4095 - 2200) { if (n > space) n = space; audio_ring_push(abuf, n); } /* too far ahead: drop (keeps latency < 100 ms) */

    if (g->rom_fail) { msg_t = 90; snprintf(msg, sizeof msg, "ROM READ ERROR"); g->rom_fail = false; }
    if (savsz && g->ram_dirty) {
      if (!dirty_at) dirty_at = now ? now : 1;
      else if (now - dirty_at > 3000) {
        gb_save_prepare(g);
        if (side_save(&rom, sav, gb_save_ptr(g), savsz)) { g->ram_dirty = false; dirty_at = 0; }
        else dirty_at = now; /* USB linked or card trouble: try again later */
      }
    }
    if (msg_t > 0) { msg_t--; gfx_rect(0, SH - 10, SW, 10, C_BG); gfx_text(3, SH - 8, msg, C_ACC2); }
    gfx_flush_start(); inflight = true; /* the next iteration's undrawn frame hides the transfer */
  }
quit:
  gfx_flush_wait();
  if (savsz && g->ram_dirty) { gb_save_prepare(g); side_save(&rom, sav, gb_save_ptr(g), savsz); }
  audio_ring_clear();
  os_chords(true);
  held = 0; pressed = 0;
  os_clear_exit();
  free(pool); free(g);
  return NULL;
}