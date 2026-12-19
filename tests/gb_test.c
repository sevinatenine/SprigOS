/* Host smoke test for src/gb.c:  gcc -O2 -o gb_test tests/gb_test.c src/gb.c && ./gb_test */
#include "../src/gb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t rom[0x8000];
static uint32_t rd(void *c, uint32_t off, uint8_t *d, uint32_t n) { (void)c; if (off >= sizeof rom) return 0; if (off + n > sizeof rom) n = sizeof rom - off; memcpy(d, rom + off, n); return n; }
static int bad;
#define CHECK(c, m) do { int ok_ = !!(c); printf("  %s %s\n", ok_ ? "ok  " : "FAIL", m); if (!ok_) bad++; } while (0)
int main(void) {
  /* LD SP; EI+IE=vblank; sum 1..100 into HL, store to C000/C001; HALT loop. vblank handler: ++[C002] */
  static const uint8_t code[] = {0x31,0xFE,0xFF, 0x3E,0x01,0xE0,0xFF, 0xFB,
    0x21,0,0, 0x01,100,0, 0x09,0x0B,0x78,0xB1,0x20,0xFA,
    0x7C,0xEA,0x01,0xC0, 0x7D,0xEA,0x00,0xC0, 0x76,0x18,0xFD};
  static const uint8_t isr[] = {0xF5,0xFA,0x02,0xC0,0x3C,0xEA,0x02,0xC0,0xF1,0xD9};
  rom[0x101] = 0xC3; rom[0x102] = 0x50; rom[0x103] = 0x01;
  memcpy(rom + 0x150, code, sizeof code); memcpy(rom + 0x40, isr, sizeof isr);
  rom[0x147] = 0; static uint8_t pool[8 * GB_PAGE_SIZE];
  uint32_t need = gb_alloc_size(rom, sizeof rom, NULL);
  Gb *g = calloc(1, need);
  CHECK(!gb_init(g, rd, NULL, sizeof rom, pool, 8), "init");
  static uint16_t fb[GB_W * 128]; static int16_t ab[2000];
  for (int i = 0; i < 10; i++) { gb_set_target(g, fb, GB_W, 128); gb_set_audio(g, ab, 2000); gb_frame(g); }
  printf("  HL sum = %02X%02X (want 13BA: 5050)\n", g->wram[1], g->wram[0]);
  CHECK(g->wram[1] == 0x13 && g->wram[0] == 0xBA, "sum 1..100 = 5050");
  CHECK(g->wram[2] == 11, "vblank interrupts counted 11");
  CHECK(gb_audio_count(g) > 360 && gb_audio_count(g) < 375, "audio samples produced");
  uint8_t *snap = malloc(gb_state_size(g)); memcpy(snap, gb_state_ptr(g), gb_state_size(g));
  gb_frame(g); uint8_t a1 = g->wram[2];
  memcpy(gb_state_ptr(g), snap, gb_state_size(g)); gb_state_loaded(g);
  gb_frame(g);
  CHECK(g->wram[2] == a1, "state restore replays the same future");
  return bad;
}
