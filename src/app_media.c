/* Media player: plays one .smf file (audio and/or video) that sits on the Sprig drive. The file list
 * is the shared browser in app_files.c. Audio streams from flash on core 1 (see audio.c); this code only
 * decodes video frames on core 0, using the audio playhead as the master clock so picture and sound
 * stay in sync. Flash files must be contiguous (XIP pointer from fs_map()); files on the SD card are streamed. */
#include "sprig.h"
#include "smf.h"
#include "fs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/stdlib.h"

static void fmt_time(char *b, size_t n, uint32_t ms) {
  snprintf(b, n, "%u:%02u", (unsigned)(ms / 60000), (unsigned)((ms / 1000) % 60));
}

/* Bring the decoder to `target`, decoding at most a few frames per tick and jumping to the
 * nearest keyframe when we're far behind or the user seeked. */
static void sync_video(SmfVideo *v, int *cur, uint32_t target) {
  if ((int)target == *cur) return;
  if (*cur < 0 || (int)target < *cur || (int)target - *cur > 8) {
    uint32_t k = smf_video_find_key(v, target);
    if (*cur < 0 || (int)target < *cur || (int)k > *cur) { smf_video_decode(v, k); *cur = (int)k; }
  }
  for (int budget = 12; *cur < (int)target && budget; budget--) smf_video_decode(v, (uint32_t)++*cur);
}

/* ---- SD streaming: audio goes through a small RAM ring that core 0 keeps topped up ---- */
#define RING_BLOCKS 16 /* 4 KB = ~0.7 s of audio at 11 kHz */
static struct {
  uint8_t ring[RING_BLOCKS * ADPCM_BLOCK_BYTES];
  const FsEntry *e; const SmfHeader *h;
  uint32_t base, fed, total_blocks;
  bool on;
} sx;

static void sx_load(uint32_t blk) { /* read audio block `blk` of the file into its ring slot */
  uint8_t *dst = sx.ring + ((blk - sx.base) % RING_BLOCKS) * ADPCM_BLOCK_BYTES;
  uint32_t got = fs_read(sx.e, sx.h->a_off + blk * ADPCM_BLOCK_BYTES, dst, ADPCM_BLOCK_BYTES);
  if (got < ADPCM_BLOCK_BYTES) memset(dst + got, 0, ADPCM_BLOCK_BYTES - got);
}
static void sx_pump(void) { /* runs in os_frame()'s idle time; never writes a slot the decoder may still be reading */
  if (!sx.on || !audio_pcm_active()) return;
  uint32_t cur = audio_pcm_cur_block();
  while (sx.fed < sx.total_blocks && sx.fed <= cur + RING_BLOCKS - 2) sx_load(sx.fed++);
}
static bool sx_audio_start(uint32_t start_sample) {
  const SmfHeader *h = sx.h;
  sx.on = false;
  audio_pcm_stop();
  sx.total_blocks = (h->a_samples + ADPCM_BLOCK_SAMPLES - 1) / ADPCM_BLOCK_SAMPLES;
  sx.base = start_sample / ADPCM_BLOCK_SAMPLES;
  if (sx.base >= sx.total_blocks) sx.base = sx.total_blocks - 1;
  sx.fed = sx.base;
  while (sx.fed < sx.total_blocks && sx.fed < sx.base + RING_BLOCKS - 1) sx_load(sx.fed++); /* prefill */
  bool ok = audio_pcm_start_stream(sx.ring, RING_BLOCKS, h->a_samples, h->a_rate, start_sample);
  sx.on = ok;
  return ok;
}
static uint32_t sx_rd(void *ctx, uint32_t off, void *dst, uint32_t n) { return fs_read((const FsEntry *)ctx, off, dst, n); }

static void play(const uint8_t *f, const FsEntry *sd) {
  static SmfHeader hdr_ram;
  static FsEntry sd_entry; /* the caller's list may be reloaded while we play: keep our own copy */
  const SmfHeader *h;
  if (sd) {
    sd_entry = *sd; sd = &sd_entry;
    if (fs_read(sd, 0, &hdr_ram, sizeof hdr_ram) != sizeof hdr_ram || !smf_check(&hdr_ram)) return;
    h = &hdr_ram;
  } else {
    if (!smf_check(f)) return;
    h = (const SmfHeader *)f;
  }
  const bool has_a = (h->flags & SMF_F_AUDIO) && h->a_rate && h->a_samples;
  const bool has_v = (h->flags & SMF_F_VIDEO) != 0;
  const uint32_t dur = h->duration_ms ? h->duration_ms : 1;
  SmfVideo v; uint8_t *ba = NULL, *bb = NULL, *fbuf = NULL; int cur = -1;

  if (has_v) {
    size_t n = (size_t)h->v_w * h->v_h;
    ba = malloc(n); bb = malloc(n);
    bool opened = false;
    if (ba && bb) {
      if (sd) {
        uint32_t cap = smf_video_frame_cap(h);
        fbuf = malloc(cap);
        opened = fbuf && smf_video_open_stream(&v, h, sx_rd, (void *)sd, ba, bb, fbuf, cap);
      } else opened = smf_video_open(&v, f, ba, bb);
    }
    if (!opened) {
      free(ba); free(bb); free(fbuf);
      for (int i = 0; i < 60 && os_frame(); i++) { gfx_clear(C_BG); gfx_text(8, 56, "CAN'T OPEN VIDEO (RAM?)", C_BAD); }
      os_clear_exit();
      return;
    }
  }
  audio_stop(); /* stop synth music so the media owns the speaker */
  if (sd) { sx.e = sd; sx.h = h; os_set_idle(sx_pump); }

  bool paused = false, ended = false;
  uint64_t clock_us = 0, last = time_us_64(), hud_until = last / 1000 + 3000;
  int bars[16] = {0};

  #define CUR_MS() (has_a ? (uint32_t)((uint64_t)audio_pcm_pos() * 1000 / h->a_rate) : (uint32_t)(clock_us / 1000))
  #define SEEK(ms_) do {                                                            \
      uint32_t t_ = (ms_) > (int32_t)(dur - 1) ? dur - 1 : ((ms_) < 0 ? 0 : (uint32_t)(ms_)); \
      if (has_a) { uint32_t s_ = (uint32_t)((uint64_t)t_ * h->a_rate / 1000); \
                   if (sd) sx_audio_start(s_); else audio_pcm_start(f + h->a_off, h->a_samples, h->a_rate, s_); \
                   if (paused) audio_pcm_pause(true); }                             \
      clock_us = (uint64_t)t_ * 1000; ended = false;                                \
    } while (0)
  SEEK(0);

  while (os_frame()) {
    uint64_t now = time_us_64();
    if (!paused && !ended) clock_us += now - last;
    last = now;
    uint32_t ms = CUR_MS();
    if (ms > dur) ms = dur;
    if (!ended && ((has_a && !audio_pcm_active() && !paused) || (!has_a && ms >= dur - 1))) ended = true;

    if (pressed) hud_until = now / 1000 + 2500;
    if (pressed & BM(B_L)) {
      if (ended) { paused = false; SEEK(0); }
      else { paused = !paused; if (has_a) audio_pcm_pause(paused); }
    }
    if (pressed & BM(B_D)) SEEK((int32_t)ms + 5000);
    if (pressed & BM(B_A)) SEEK((int32_t)ms - 5000);

    gfx_clear(0);
    bool hud = paused || ended || (now / 1000) < hud_until;
    if (has_v) {
      uint32_t target = (uint32_t)((uint64_t)ms * h->v_fps / 1000);
      if (target >= h->v_frames) target = h->v_frames - 1;
      sync_video(&v, &cur, target);
      smf_video_render(&v, fb, SW, SH);
    } else {
      hud = true;
      gfx_text(4, 4, "NOW PLAYING", C_DIM);
      char t[25]; memcpy(t, h->title, 24); t[24] = 0;
      gfx_text_s(4, 16, t, C_ACC, 1);
      uint32_t lv = audio_pcm_level();
      for (int i = 0; i < 16; i++) {
        int target = paused || ended ? 2 : (int)(lv * (40 + (uint32_t)rand() % 60) / 100 * 64 / 32768) + 2;
        bars[i] += (target - bars[i]) / 2;
        gfx_rect(8 + i * 9, 100 - bars[i], 7, bars[i], RGB(120 + i * 8, 100, 255 - i * 10));
      }
    }
    if (hud) {
      gfx_rect(0, SH - 13, SW, 13, C_BG);
      gfx_rect(0, SH - 3, SW, 3, C_DIM);
      gfx_rect(0, SH - 3, (int)((uint64_t)SW * ms / dur), 3, C_ACC);
      char a[12], b[12], line[40];
      fmt_time(a, sizeof a, ms); fmt_time(b, sizeof b, dur);
      snprintf(line, sizeof line, "%s/%s %s", a, b, ended ? "END L:AGAIN" : (paused ? "PAUSED" : "A/D SEEK L:PAUSE"));
      gfx_text(2, SH - 11, line, C_FG);
      if (has_v) { char t[25]; memcpy(t, h->title, 24); t[24] = 0; gfx_rect(0, 0, SW, 10, C_BG); gfx_text(2, 1, t, C_ACC); }
    }
  }
  if (sd) { os_set_idle(NULL); sx.on = false; }
  audio_pcm_stop();
  free(ba); free(bb); free(fbuf);
  os_clear_exit(); /* A+J leaves the player, back to the list */
}

void media_play_file(const uint8_t *f) { play(f, NULL); }
void media_play_sd(const FsEntry *e) { play(NULL, e); }
