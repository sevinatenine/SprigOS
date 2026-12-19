/* Host-side check of the portable decoder: decodes every frame + all audio of an .smf and dumps
 * them, and verifies that seeking via keyframes gives identical pictures.
 * build: gcc -O2 -I../src host_test.c ../src/smf.c -o host_test
 * usage: host_test file.smf frames.bin audio.raw */
#include "smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* stand-in for fs_read() on an SD card: the decoder may only see the file through this */
static const uint8_t *g_file; static size_t g_len;
static uint32_t rd_cb(void *ctx, uint32_t off, void *dst, uint32_t n) {
  (void)ctx;
  if (off >= g_len) return 0;
  if (n > g_len - off) n = (uint32_t)(g_len - off);
  memcpy(dst, g_file + off, n);
  return n;
}
static uint32_t sum(const uint8_t *p, size_t n) { uint32_t s = 5381; while (n--) s = s * 33 + *p++; return s; }

int main(int argc, char **argv) {
  if (argc < 4) return 2;
  FILE *f = fopen(argv[1], "rb"); fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t *file = aligned_alloc(256, (n + 255) & ~255L); if (fread(file, 1, n, f) != (size_t)n) return 2;
  fclose(f);
  const SmfHeader *h = (const SmfHeader *)file;
  if (!smf_check(file)) { puts("bad header"); return 1; }

  if (h->flags & SMF_F_VIDEO) {
    size_t sz = (size_t)h->v_w * h->v_h;
    SmfVideo v; uint8_t *a = malloc(sz), *b = malloc(sz);
    smf_video_open(&v, file, a, b);
    FILE *o = fopen(argv[2], "wb");
    uint32_t *sums = malloc(4 * h->v_frames);
    for (uint32_t i = 0; i < h->v_frames; i++) {
      smf_video_decode(&v, i); fwrite(v.cur, 1, sz, o); sums[i] = sum(v.cur, sz);
    }
    fclose(o);
    /* seek test: jump to nearest keyframe then play forward */
    SmfVideo w; uint8_t *c = malloc(sz), *d = malloc(sz);
    smf_video_open(&w, file, c, d);
    int bad = 0;
    for (uint32_t t = 0; t < h->v_frames; t += 3 + (t % 5)) {
      uint32_t k = smf_video_find_key(&w, t);
      for (uint32_t i = k; i <= t; i++) smf_video_decode(&w, i);
      if (sum(w.cur, sz) != sums[t]) bad++;
    }
    printf("video: %u frames, seek mismatches: %d\n", h->v_frames, bad);
    /* stream mode (SD card path): header in RAM, everything else via rd_cb. Must match flash mode exactly. */
    g_file = file; g_len = (size_t)n;
    SmfHeader hdr_ram; memcpy(&hdr_ram, file, sizeof hdr_ram);
    uint32_t cap = smf_video_frame_cap(&hdr_ram);
    uint8_t *fb = malloc(cap);
    SmfVideo s2; uint8_t *e = malloc(sz), *g = malloc(sz);
    if (!smf_video_open_stream(&s2, &hdr_ram, rd_cb, NULL, e, g, fb, cap)) { puts("stream open failed"); return 1; }
    int sbad = 0;
    for (uint32_t i = 0; i < h->v_frames; i++) { smf_video_decode(&s2, i); if (sum(s2.cur, sz) != sums[i]) sbad++; }
    SmfVideo s3; uint8_t *e3 = malloc(sz), *g3 = malloc(sz);
    smf_video_open_stream(&s3, &hdr_ram, rd_cb, NULL, e3, g3, fb, cap);
    for (uint32_t t = 0; t < h->v_frames; t += 3 + (t % 5)) {
      uint32_t k = smf_video_find_key(&s3, t);
      for (uint32_t i = k; i <= t; i++) smf_video_decode(&s3, i);
      if (sum(s3.cur, sz) != sums[t]) sbad++;
    }
    printf("stream video: %u frames, mismatches vs flash mode: %d (frame cap %u bytes)\n", h->v_frames, sbad, (unsigned)cap);
    if (sbad) return 1;
    /* render check: scale + centre must stay inside a 160x128 buffer */
    static uint16_t scr[160 * 128];
    smf_video_render(&v, scr, 160, 128);
    if (bad) return 1;
  }
  if (h->flags & SMF_F_AUDIO) {
    FILE *o = fopen(argv[3], "wb");
    const uint8_t *blk = file + h->a_off;
    uint32_t done = 0;
    while (done < h->a_samples) {
      int pred = (int16_t)(blk[0] | (blk[1] << 8)), idx = blk[2];
      for (int i = 0; i < ADPCM_BLOCK_SAMPLES && done < h->a_samples; i++, done++) {
        uint8_t byte = blk[4 + (i >> 1)]; int nib = (i & 1) ? byte >> 4 : byte & 15;
        pred = smf_adpcm_step(pred, &idx, nib);
        int16_t s = (int16_t)pred; fwrite(&s, 2, 1, o);
      }
      blk += ADPCM_BLOCK_BYTES;
    }
    fclose(o);
    printf("audio: %u samples\n", h->a_samples);
  }
  return 0;
}
