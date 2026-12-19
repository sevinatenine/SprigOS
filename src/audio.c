/* Audio engine. Sprig's speaker is driven by a MAX98357A I2S amplifier, so we send 16-bit I2S
 * (PIO + DMA double buffer) at 22.05 kHz. Everything here runs on CORE 1: synth music, beeps and
 * streamed ADPCM media are mixed in the DMA interrupt, so core 0 (games/apps) is never slowed down. */
#include "sprig.h"
#include "smf.h"
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "pico/flash.h"
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "sprig_i2s.pio.h"

#define SR 22050
#define BUF_FRAMES 256 /* 11.6 ms per buffer */
#define AMP 9000

typedef struct { uint32_t ph, inc, left; uint16_t idx; bool done; } Voice;

static volatile const Song *cur;
static volatile bool playing, looping;
static volatile uint8_t vol = 7;
static Voice mv[2], sv;
static uint32_t bufs[2][BUF_FRAMES];
static uint dma_ch;
static uint8_t cur_buf;
/* /256, ~3.5 dB steps. Full scale is deliberately ~4 dB below the old table (was ..., 171, 256): the amp's peak current
 * goes with output power, and on AAA cells that peak pulled the supply down far enough to dim the backlight.
 * Raise the top entries again if you run on USB power and want it louder. */
static const uint16_t gain_saver[11] = {0, 4, 6, 9, 14, 21, 32, 47, 71, 107, 160}; /* SPEAKER LIMIT on (default): easy on AAA cells */
static const uint16_t gain_loud[11]  = {0, 6, 9, 14, 21, 32, 47, 71, 107, 171, 256}; /* SPEAKER LIMIT off: full output, best on USB power */
static const uint16_t *volatile gain = gain_saver;

/* ---- JS voice: a ring of 16-bit samples that core 0 fills (Sprig game tunes) and the mixer drains ---- */
#define JR_SIZE 4096 /* samples, power of two: 186 ms of slack for a slow JS frame */
static int16_t jr[JR_SIZE];
static volatile uint32_t jr_r, jr_w;

/* ---- PCM voice: streams IMA-ADPCM straight from flash (used by the media player) ---- */
static struct {
  const uint8_t *blk;               /* start of the current 256-byte block */
  const uint8_t *ring, *ring_end;   /* stream mode (SD): blk wraps inside this RAM ring instead of running on in flash */
  volatile bool stream;
  uint32_t total, step, phase;      /* total samples; step = rate/22050 in 16.16 */
  volatile uint32_t pos;            /* samples decoded so far (playhead is ~2 behind) */
  uint16_t bi, lvl;                 /* index inside block; recent peak level */
  int32_t pred, s0, s1;
  int idx;
  volatile bool active, paused, ended;
} pcm;

static inline int32_t __not_in_flash_func(pcm_next)(void) {
  if (pcm.pos >= pcm.total) { pcm.ended = true; return pcm.pred; }
  if (pcm.bi == ADPCM_BLOCK_SAMPLES) { pcm.blk += ADPCM_BLOCK_BYTES; if (pcm.stream && pcm.blk >= pcm.ring_end) pcm.blk = pcm.ring; pcm.bi = 0; }
  if (pcm.bi == 0) { pcm.pred = (int16_t)(pcm.blk[0] | (pcm.blk[1] << 8)); pcm.idx = pcm.blk[2]; }
  uint8_t byte = pcm.blk[4 + (pcm.bi >> 1)];
  int nib = (pcm.bi & 1) ? byte >> 4 : byte & 15;
  pcm.bi++; pcm.pos++;
  pcm.pred = smf_adpcm_step(pcm.pred, &pcm.idx, nib);
  return pcm.pred;
}

static inline void __not_in_flash_func(step)(Voice *v, const Note *t, uint16_t n) {
  if (v->left == 0) {
    if (v->idx >= n) { v->done = true; v->inc = 0; return; }
    uint32_t f = t[v->idx].f;
    v->inc = f ? (uint32_t)(((uint64_t)f << 32) / SR) : 0;
    v->left = (uint32_t)t[v->idx].ms * SR / 1000;
    v->idx++;
  }
  v->left--;
}

/* one mixed 16-bit sample */
static inline int32_t __not_in_flash_func(mix_sample)(void) {
  int32_t s = 0;

  if (playing) {
    const Song *S = (const Song *)cur;
    step(&mv[0], S->a, S->na);
    step(&mv[1], S->b, S->nb);
    for (int i = 0; i < 2; i++)
      if (mv[i].inc) { mv[i].ph += mv[i].inc; s += (mv[i].ph >> 31) ? AMP : -AMP; }
    if (mv[0].done && mv[1].done) {
      if (looping) { mv[0] = (Voice){0}; mv[1] = (Voice){0}; }
      else playing = false;
    }
  }
  if (sv.left) { sv.left--; sv.ph += sv.inc; s += (sv.ph >> 31) ? AMP : -AMP; }

  if (pcm.active && !pcm.paused) {
    int32_t a = pcm.s0 + (((pcm.s1 - pcm.s0) * (int32_t)(pcm.phase >> 8)) >> 8); /* linear interpolation */
    s += a >> 1;
    int32_t m = a < 0 ? -a : a;
    if (m > pcm.lvl) pcm.lvl = m; else pcm.lvl -= pcm.lvl >> 9;
    pcm.phase += pcm.step;
    if (pcm.phase >= 65536) { pcm.phase -= 65536; pcm.s0 = pcm.s1; pcm.s1 = pcm_next(); }
    if (pcm.ended && pcm.pos >= pcm.total) pcm.active = false;
  }

  if (jr_r != jr_w) { s += jr[jr_r & (JR_SIZE - 1)] >> 1; jr_r++; }
  s = (s * (int32_t)gain[vol]) >> 8;
  if (s > 32767) s = 32767;
  if (s < -32768) s = -32768;
  return s;
}

static void __not_in_flash_func(fill)(uint32_t *b) {
  for (int i = 0; i < BUF_FRAMES; i++) {
    uint32_t v = (uint16_t)mix_sample();
    b[i] = (v << 16) | v; /* same sample left and right: works whichever channel the amp uses */
  }
}

static void __not_in_flash_func(dma_isr)(void) {
  dma_hw->ints0 = 1u << dma_ch;
  uint8_t done = cur_buf;
  cur_buf ^= 1;
  dma_hw->ch[dma_ch].transfer_count = BUF_FRAMES;
  dma_hw->ch[dma_ch].al3_read_addr_trig = (uint32_t)bufs[cur_buf]; /* start the other buffer right away */
  fill(bufs[done]);                                                /* refill the one that just finished */
}

static volatile bool core1_ready;
static void core1_main(void) {
  /* The USB drive writes flash from core 0. Core 1 streams audio out of flash (XIP), so it must be
   * parked in RAM during an erase/program: registering it here lets flash_safe_execute() do that.
   * (Audio hiccups for a moment while the drive is being written; that's expected.) */
  flash_safe_execute_core_init();
  core1_ready = true;
  PIO pio = pio0; uint sm = 0;
  uint off = pio_add_program(pio, &sprig_i2s_program);
  float div = (float)clock_get_hz(clk_sys) / (SR * 64.0f);
  sprig_i2s_init(pio, sm, off, PIN_I2S_DATA, PIN_I2S_BCLK, div);

  fill(bufs[0]); fill(bufs[1]);
  cur_buf = 0;
  dma_ch = dma_claim_unused_channel(true);
  dma_channel_config c = dma_channel_get_default_config(dma_ch);
  channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
  channel_config_set_read_increment(&c, true);
  channel_config_set_write_increment(&c, false);
  channel_config_set_dreq(&c, pio_get_dreq(pio, sm, true));
  dma_channel_configure(dma_ch, &c, &pio->txf[sm], bufs[0], BUF_FRAMES, false);
  dma_channel_set_irq0_enabled(dma_ch, true);
  irq_set_exclusive_handler(DMA_IRQ_0, dma_isr);
  irq_set_enabled(DMA_IRQ_0, true);
  dma_channel_start(dma_ch);
  pio_sm_set_enabled(pio, sm, true);
  for (;;) __wfi();
}

void audio_init(void) {
  multicore_launch_core1(core1_main);
  /* the first flash write (formatting a blank drive) can happen right after this, so wait for core 1 */
  for (uint32_t t = 0; !core1_ready && t < 200000; t++) sleep_us(10);
}
void audio_set_limit(bool on) { gain = on ? gain_saver : gain_loud; }
uint32_t audio_ring_space(void) { return JR_SIZE - 1 - (jr_w - jr_r); }
void audio_ring_push(const int16_t *s, uint32_t n) {
  uint32_t w = jr_w;
  for (uint32_t i = 0; i < n; i++) jr[(w + i) & (JR_SIZE - 1)] = s[i];
  __dmb();
  jr_w = w + n;
}
void audio_ring_clear(void) { jr_r = jr_w; }
void audio_set_volume(int v) { if (v < 0) v = 0; if (v > 10) v = 10; vol = v; }
int audio_get_volume(void) { return vol; }

void audio_beep(int hz, int ms) {
  sv.left = 0; sv.ph = 0;
  sv.inc = (uint32_t)(((uint64_t)hz << 32) / SR);
  sv.left = (uint32_t)ms * SR / 1000;
}
void audio_tone(int hz) { /* does not reset phase, so a held note stays click-free */
  sv.inc = (uint32_t)(((uint64_t)hz << 32) / SR);
  sv.left = SR / 15;
}
void audio_play(const Song *s, bool loop) {
  playing = false;
  mv[0] = (Voice){0}; mv[1] = (Voice){0};
  cur = s; looping = loop; playing = true;
}
void audio_stop(void) { playing = false; }
bool audio_playing(void) { return playing; }
const Song *audio_current(void) { return (const Song *)cur; }

/* ---- PCM API (call from core 0) ---- */
bool audio_pcm_start(const uint8_t *adpcm, uint32_t samples, uint16_t rate, uint32_t start) {
  if (!rate || rate > SR || !samples) return false;
  if (start >= samples) start = samples - 1;
  pcm.active = false;
  sleep_us(150); /* let a running mix finish before we touch the state */
  pcm.stream = false;
  uint32_t blk = start / ADPCM_BLOCK_SAMPLES;
  pcm.blk = adpcm + blk * ADPCM_BLOCK_BYTES;
  pcm.bi = 0; pcm.pos = blk * ADPCM_BLOCK_SAMPLES; pcm.total = samples;
  pcm.step = ((uint32_t)rate << 16) / SR; pcm.phase = 0; pcm.lvl = 0;
  pcm.ended = false; pcm.paused = false;
  for (uint32_t skip = start - pcm.pos; skip; skip--) pcm_next(); /* decode+discard up to the seek point */
  pcm.s0 = pcm_next(); pcm.s1 = pcm_next();
  __dmb();
  pcm.active = true;
  return true;
}
/* Streamed variant for media that is not in flash (SD card). `ring` holds nblocks consecutive 256-byte ADPCM
 * blocks, filled by the caller: slot 0 = block start/504, slot 1 = the next one, ... The caller then keeps
 * topping it up from core 0 (see audio_pcm_cur_block) so core 1 never waits on the card. */
bool audio_pcm_start_stream(const uint8_t *ring, uint32_t nblocks, uint32_t samples, uint16_t rate, uint32_t start) {
  if (!rate || rate > SR || !samples || nblocks < 4) return false;
  if (start >= samples) start = samples - 1;
  pcm.active = false;
  sleep_us(150);
  uint32_t blk = start / ADPCM_BLOCK_SAMPLES;
  pcm.ring = ring; pcm.ring_end = ring + nblocks * ADPCM_BLOCK_BYTES; pcm.stream = true;
  pcm.blk = ring;
  pcm.bi = 0; pcm.pos = blk * ADPCM_BLOCK_SAMPLES; pcm.total = samples;
  pcm.step = ((uint32_t)rate << 16) / SR; pcm.phase = 0; pcm.lvl = 0;
  pcm.ended = false; pcm.paused = false;
  for (uint32_t skip = start - pcm.pos; skip; skip--) pcm_next();
  pcm.s0 = pcm_next(); pcm.s1 = pcm_next();
  __dmb();
  pcm.active = true;
  return true;
}
uint32_t audio_pcm_cur_block(void) { return pcm.pos / ADPCM_BLOCK_SAMPLES; } /* block being decoded (never ahead of the real one by more than 1) */
void audio_pcm_stop(void) { pcm.active = false; }
void audio_pcm_pause(bool p) { pcm.paused = p; }
bool audio_pcm_active(void) { return pcm.active; }
uint32_t audio_pcm_pos(void) {
  uint32_t p = pcm.pos;
  if (pcm.ended || !pcm.active) return p > pcm.total ? pcm.total : p;
  return p > 2 ? p - 2 : 0;
}
uint16_t audio_pcm_level(void) { return pcm.lvl; }