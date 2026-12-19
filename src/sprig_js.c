/* Sprig games: runs a .js game from the Sprig game editor on JerryScript, using Hack Club's Spade engine
 * (src/js/shared/, copied from the old stock firmware) with SprigOS doing the screen, buttons and sound.
 *
 *   screen : the engine renders straight into fb[] (the launcher's framebuffer), os_frame() flushes it
 *   input  : os_frame() button edges -> engine.js onInput handlers (W S A D I K J L, same as the stock firmware)
 *   sound  : playTune() -> piano.c writes 22.05 kHz samples into a ring that core 1 mixes (audio.c)
 *
 * In-game chords (HELD, so normal play never triggers them):  A+J hold 1 s = quit   W+I / S+K hold = volume
 * Only compiled when src/js/jerry/lib/libjerry-core.a exists (run tools/build_jerry.sh); otherwise app_js.c's stub is used. */
#include "sprig.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pico/stdlib.h"

#define dbg(x) ((void)0)
#define dbgf(...) ((void)0)
#define yell(x) ((void)0)
#define SPADE_AUDIO 1 /* enables native.piano_queue_song & co in module_native.c */

#include "jerryscript.h"
#include "shared/sprig_engine/base_engine.c"
#include "shared/sprig_engine/module_native.c"
#include "shared/js_runtime/jerry_mem.h"
#include "shared/js_runtime/jerryxx.c"
#include "shared/js_runtime/js.h"
/* piano.c has its own Note / Song types; keep them apart from the synth Note / Song types in sprig.h */
#define Note PianoNote
#define Song PianoSong
#include "shared/audio/piano.c"
#undef Note
#undef Song

char errorbuf[512] = "";
Color errorbuf_color;
static void fatal_error(void) {}
#include "shared/ui/errorbuf.h"

static void piano_jerry_song_free(void *p) { jerry_release_value((jerry_value_t)p); }
static int piano_jerry_song_chars(void *p, char *buf, int buf_len) {
  return (int)jerry_string_to_char_buffer((jerry_value_t)p, (jerry_char_t *)buf, (jerry_size_t)buf_len);
}

static uint16_t *px;
static void write_pixel(Color c) { *px++ = c; }

/* Keeps the tune ring topped up. Runs from os_frame()'s idle time, so it never competes with the game's own code. */
static void audio_pump(void) {
  if (!piano_any_active()) return;
  if (audio_ring_space() < 256) return;
  int16_t tmp[256];
  piano_fill_sample_buf(tmp, 256);
  audio_ring_push(tmp, 256);
}

static const uint8_t pin_map[B_COUNT] = {B_W, B_S, B_A, B_D, B_I, B_K, B_J, B_L}; /* engine.js order: w s a d i k j l */

int sprig_js_run(const char *src, uint32_t len) {
  jerry_init(JERRY_INIT_EMPTY);
  spade_state.press_cb = 0; spade_state.frame_cb = 0;
  js_failed = false;
  memset(errorbuf, 0, sizeof errorbuf);
  errorbuf_color = color16(255, 60, 60);
  init(sprite_free_jerry_object);
  piano_reset();
  piano_init((PianoOpts){.song_free = piano_jerry_song_free, .song_chars = piano_jerry_song_chars});
  audio_ring_clear();

  js_run(src, len); /* on failure errorbuf holds the message, which the frame loop below draws in red */

  os_chords(false);
  os_set_idle(audio_pump);
  uint64_t last = time_us_64();
  uint32_t quit_ms = 0, volup_ms = 0, voldn_ms = 0;
  for (;;) {
    render_errorbuf();
    {
      BoundsRect rect = {0};
      render_calc_bounds(&rect);
      for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) fb[y * SW + x] = render_pixel(&rect, x, y);
    }
    if (quit_ms > 250) { /* quit progress bar */
      gfx_rect(0, SH - 4, SW, 4, RGB(0, 0, 0));
      gfx_rect(0, SH - 3, (int)(SW * (quit_ms > 1000 ? 1000 : quit_ms) / 1000), 2, RGB(255, 200, 40));
    }
    os_frame();

    uint32_t ms = 33;
    uint8_t wi = BM(B_W) | BM(B_I), sk = BM(B_S) | BM(B_K), aj = BM(B_A) | BM(B_J);
    quit_ms = (held & aj) == aj ? quit_ms + ms : 0;
    volup_ms = (held & wi) == wi ? volup_ms + ms : 0;
    voldn_ms = (held & sk) == sk ? voldn_ms + ms : 0;
    if (quit_ms >= 1000) break;
    if (volup_ms >= 400) { volup_ms = 0; audio_set_volume(audio_get_volume() + 1); os_show_volume(); }
    if (voldn_ms >= 400) { voldn_ms = 0; audio_set_volume(audio_get_volume() - 1); os_show_volume(); }

    for (int i = 0; i < 8; i++) if (pressed & BM(pin_map[i])) spade_call_press(i);
    js_promises();
    uint64_t now = time_us_64();
    int dt = (int)((now - last) / 1000u);
    last = now;
    spade_call_frame(dt);
  }

  os_set_idle(NULL);
  audio_ring_clear();
  piano_reset();
  jerry_cleanup();
  os_chords(true);
  os_clear_exit();
  return 0;
}
