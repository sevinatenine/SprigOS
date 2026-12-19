/* SMF1 - Sprig Media Format.  Portable C (no Pico dependencies) so it can be tested on a PC.
 *
 * One file = optional audio track + optional video track, both stored so the Pico can use
 * them straight out of flash (XIP) with almost no RAM.
 *
 *   0x000  SmfHeader (128 bytes)
 *   0x080  palette: 256 x RGB565 little-endian (512 bytes)  -> full colour, NOT limited to 16
 *   0x280  audio: IMA-ADPCM 4-bit mono in 256-byte blocks (4-byte header + 252 data bytes = 504 samples)
 *          block header = int16 predictor, uint8 step index, uint8 0   (state BEFORE first nibble)
 *          nibbles are low-nibble-first.  Each block is independently seekable.
 *   ....   video frame table: (v_frames + 1) x uint32.  bit31 = keyframe, low 31 bits = file offset
 *          of the frame data; the last entry is the end offset.
 *   ....   video frames (palette-indexed, 4x4 block codec, see smf.c)
 *
 * .smf files are ordinary files on the Sprig drive (FAT volume in flash). To play one it must be stored
 * contiguously, which fs_map() checks; the player then reads it in place through XIP.
 */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define SMF_F_AUDIO 1
#define SMF_F_VIDEO 2
#define SMF_PAL_OFFSET 128
#define ADPCM_BLOCK_BYTES 256
#define ADPCM_BLOCK_SAMPLES 504

typedef struct {
  char magic[4];             /* "SMF1" */
  char title[24];
  uint32_t a_off, a_bytes, a_samples;
  uint32_t v_tab_off, v_frames, duration_ms;
  uint16_t a_rate, v_w, v_h; /* a_rate <= 22050; v_w, v_h multiples of 4 */
  uint8_t flags, a_codec /*0=IMA4*/, v_scale /*integer upscale*/, v_fps, v_codec /*0=palvq*/, reserved;
  uint8_t pad[64];
} SmfHeader;
_Static_assert(sizeof(SmfHeader) == 128, "SmfHeader must be 128 bytes");

/* ---------- IMA ADPCM ---------- */
static const uint16_t smf_step_tab[89] = {
  7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80,
  88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544,
  598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749,
  3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635,
  13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int8_t smf_index_tab[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

static inline __attribute__((always_inline)) int32_t smf_adpcm_step(int32_t pred, int *idx, int nib) {
  int step = smf_step_tab[*idx];
  int diff = step >> 3;
  if (nib & 1) diff += step >> 2;
  if (nib & 2) diff += step >> 1;
  if (nib & 4) diff += step;
  if (nib & 8) diff = -diff;
  pred += diff;
  if (pred > 32767) pred = 32767;
  if (pred < -32768) pred = -32768;
  int i = *idx + smf_index_tab[nib & 7];
  *idx = i < 0 ? 0 : (i > 88 ? 88 : i);
  return pred;
}

/* ---------- video decoder ---------- */
/* Optional reader for files that are not memory-mapped (SD card): copy n bytes at file offset `off`. */
typedef uint32_t (*SmfReadFn)(void *ctx, uint32_t off, void *dst, uint32_t n);

typedef struct {
  const uint8_t *file;   /* NULL in stream mode */
  const SmfHeader *hdr;
  SmfReadFn rd; void *ctx;      /* stream mode: frame table + frame data are fetched through rd() */
  uint8_t *fbuf; uint32_t fcap; /* stream mode: RAM for one compressed frame (smf_video_frame_cap() bytes) */
  uint16_t pal[256];     /* RGB565 copy in RAM */
  uint8_t *cur, *ref;    /* w*h palette indices each; cur = most recently decoded frame */
  int w, h, bw, bh;
} SmfVideo;

bool smf_check(const void *file);
uint32_t smf_video_frame_cap(const SmfHeader *hdr);  /* worst-case compressed frame size: size fbuf with this */
/* Same as smf_video_open for a file that is only readable through rd() (hdr must stay valid while playing). */
bool smf_video_open_stream(SmfVideo *v, const SmfHeader *hdr, SmfReadFn rd, void *ctx,
                           uint8_t *buf_a, uint8_t *buf_b, uint8_t *fbuf, uint32_t fcap);
bool smf_video_open(SmfVideo *v, const uint8_t *file, uint8_t *buf_a, uint8_t *buf_b);
void smf_video_decode(SmfVideo *v, uint32_t frame); /* frame N-1 must have been decoded last, or N must be a keyframe */
uint32_t smf_video_find_key(const SmfVideo *v, uint32_t frame); /* latest keyframe <= frame */
void smf_video_render(const SmfVideo *v, uint16_t *dst, int dw, int dh); /* centred, integer upscaled */