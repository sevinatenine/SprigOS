/* SMF1 video decoder. Frames are 8-bit palette indices in 4x4 blocks.
 *
 * Frame data = [mode stream][payload stream]
 *   mode stream: 2 bits per block (block 0 in the low bits of byte 0), blocks in raster order
 *   payload, per block in order:
 *     mode 0 SKIP : nothing, copy the block from the previous frame
 *     mode 1 FLAT : 1 byte  = palette index, fills the block
 *     mode 2 TWO  : 4 bytes = idx0, idx1, mask_lo, mask_hi (bit k, row-major: 1 -> idx1 else idx0)
 *     mode 3 MOVE : 1 byte  = dx (low nibble) | dy (high nibble), signed -8..7, copy a 4x4 block
 *                   from the previous frame at that offset (encoder guarantees it is in bounds)
 * Keyframes use only modes 1 and 2, so playback/seeking can start at any keyframe. */
#include "smf.h"

static inline uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool smf_check(const void *file) {
  const SmfHeader *hd = (const SmfHeader *)file;
  if (memcmp(hd->magic, "SMF1", 4)) return false;
  if (hd->flags & SMF_F_VIDEO)
    if (hd->v_w % 4 || hd->v_h % 4 || !hd->v_w || !hd->v_h || !hd->v_scale || !hd->v_frames) return false;
  return true;
}

uint32_t smf_video_frame_cap(const SmfHeader *hdr) {
  uint32_t nb = (uint32_t)(hdr->v_w / 4) * (uint32_t)(hdr->v_h / 4);
  return ((nb + 3) >> 2) + 4 * nb + 8;
}

/* frame table entry n: bit31 = keyframe, low 31 bits = offset of frame n's data */
static uint32_t tab_get(const SmfVideo *v, uint32_t n) {
  if (v->rd) { uint8_t b[4] = {0}; v->rd(v->ctx, v->hdr->v_tab_off + n * 4, b, 4); return rd32(b); }
  return rd32(v->file + v->hdr->v_tab_off + n * 4);
}

bool smf_video_open_stream(SmfVideo *v, const SmfHeader *hdr, SmfReadFn rd, void *ctx,
                           uint8_t *buf_a, uint8_t *buf_b, uint8_t *fbuf, uint32_t fcap) {
  if (!smf_check(hdr) || !(hdr->flags & SMF_F_VIDEO) || !rd || fcap < smf_video_frame_cap(hdr)) return false;
  v->file = NULL; v->hdr = hdr; v->rd = rd; v->ctx = ctx; v->fbuf = fbuf; v->fcap = fcap;
  v->w = hdr->v_w; v->h = hdr->v_h; v->bw = v->w / 4; v->bh = v->h / 4;
  if (rd(ctx, SMF_PAL_OFFSET, v->pal, 512) != 512) return false;
  v->cur = buf_a; v->ref = buf_b;
  memset(buf_a, 0, (size_t)v->w * v->h);
  memset(buf_b, 0, (size_t)v->w * v->h);
  return true;
}

bool smf_video_open(SmfVideo *v, const uint8_t *file, uint8_t *buf_a, uint8_t *buf_b) {
  if (!smf_check(file)) return false;
  v->file = file; v->rd = NULL; v->ctx = NULL; v->fbuf = NULL; v->fcap = 0;
  v->hdr = (const SmfHeader *)file;
  if (!(v->hdr->flags & SMF_F_VIDEO)) return false;
  v->w = v->hdr->v_w; v->h = v->hdr->v_h;
  v->bw = v->w / 4; v->bh = v->h / 4;
  memcpy(v->pal, file + SMF_PAL_OFFSET, 512); /* byte copy: no alignment assumptions */
  v->cur = buf_a; v->ref = buf_b;
  memset(buf_a, 0, (size_t)v->w * v->h);
  memset(buf_b, 0, (size_t)v->w * v->h);
  return true;
}

uint32_t smf_video_find_key(const SmfVideo *v, uint32_t f) {
  if (f >= v->hdr->v_frames) f = v->hdr->v_frames - 1;
  while (f > 0 && !(tab_get(v, f) >> 31)) f--;
  return f;
}

void smf_video_decode(SmfVideo *v, uint32_t n) {
  const int W = v->w, bw = v->bw, bh = v->bh, nb = bw * bh;

  uint8_t *t = v->cur; v->cur = v->ref; v->ref = t; /* ref = previous frame, cur = target */
  uint8_t *cur = v->cur; const uint8_t *ref = v->ref;

  const uint8_t *p;
  uint32_t off = tab_get(v, n) & 0x7FFFFFFFu;
  if (v->rd) { /* stream mode: pull this frame's bytes into RAM; on any problem just repeat the previous frame */
    uint32_t end = tab_get(v, n + 1) & 0x7FFFFFFFu;
    if (end <= off || end - off > v->fcap || v->rd(v->ctx, off, v->fbuf, end - off) != end - off) {
      memcpy(cur, ref, (size_t)W * v->h);
      return;
    }
    p = v->fbuf;
  } else p = v->file + off;

  const uint8_t *modes = p, *pay = p + ((nb + 3) >> 2);
  int b = 0;
  for (int by = 0; by < bh; by++) {
    for (int bx = 0; bx < bw; bx++, b++) {
      int m = (modes[b >> 2] >> ((b & 3) * 2)) & 3;
      int off = by * 4 * W + bx * 4;
      uint8_t *d = cur + off;
      switch (m) {
        case 0: {
          const uint8_t *s = ref + off;
          for (int r = 0; r < 4; r++) memcpy(d + r * W, s + r * W, 4);
        } break;
        case 1: {
          uint8_t c = *pay++;
          for (int r = 0; r < 4; r++) memset(d + r * W, c, 4);
        } break;
        case 2: {
          uint8_t c0 = pay[0], c1 = pay[1];
          uint32_t mask = pay[2] | ((uint32_t)pay[3] << 8);
          pay += 4;
          for (int r = 0; r < 4; r++, mask >>= 4) {
            uint8_t *row = d + r * W;
            row[0] = (mask & 1) ? c1 : c0;
            row[1] = (mask & 2) ? c1 : c0;
            row[2] = (mask & 4) ? c1 : c0;
            row[3] = (mask & 8) ? c1 : c0;
          }
        } break;
        default: {
          int dx = *pay & 15, dy = *pay >> 4; pay++;
          if (dx > 7) dx -= 16;
          if (dy > 7) dy -= 16;
          const uint8_t *s = ref + off + dy * W + dx;
          for (int r = 0; r < 4; r++) memcpy(d + r * W, s + r * W, 4);
        } break;
      }
    }
  }
}

void smf_video_render(const SmfVideo *v, uint16_t *dst, int dw, int dh) {
  int s = v->hdr->v_scale, ow = v->w * s, oh = v->h * s;
  int ox = (dw - ow) / 2, oy = (dh - oh) / 2;
  if (ox < 0 || oy < 0) return;
  for (int y = 0; y < v->h; y++) {
    const uint8_t *row = v->cur + y * v->w;
    uint16_t *o = dst + (oy + y * s) * dw + ox;
    if (s == 1) {
      for (int x = 0; x < v->w; x++) o[x] = v->pal[row[x]];
    } else {
      for (int x = 0; x < v->w; x++) {
        uint16_t c = v->pal[row[x]];
        for (int k = 0; k < s; k++) o[x * s + k] = c;
      }
      for (int k = 1; k < s; k++) memcpy(o + k * dw, o, (size_t)ow * 2);
    }
  }
}