/* Boot screens. SETTINGS > BOOT SCREEN picks one (L previews it), SETTINGS > BOOT TEXT changes the name they show.
 *   THEME     the stripe splash in the current theme colours (the original)
 *   ORB       black screen, a glowing green orb swells up and shows the name (console-boot vibes)
 *   HANDHELD  light grey, the name drops in from the top and lands with a two-note ding (handheld vibes)
 *   TERMINAL  BIOS-style green text typing out, then the name
 *   SD IMAGE  shows /BOOT.RAW from the SD card (160x128 RGB565, make it with tools/make_boot_image.py); THEME if missing
 *   SD CLIP   plays a short clip, /BOOT.VID from the SD card (make it with tools/make_boot_clip.py from a GIF / video /
 *             picture folder); falls back to /BOOT.RAW, then THEME, if the file is missing or damaged
 *   NONE      straight to the launcher
 * Any button skips a boot screen. To add one: write a draw function, add it to the switch in boot_play() and to the
 * BOOT_* enum in sprig.h and the name table in app_settings.c. */
#include "sprig.h"
#include "fs.h"
#include "sd.h"
#include <string.h>

static int text_x(const char *t, int scale) { return (SW - 6 * scale * (int)strlen(t)) / 2; }

/* soft radial glow, blended over what is already in the frame */
static void glow(int cx, int cy, int R, uint16_t core, int max) {
  for (int y = cy - R; y <= cy + R; y++)
    for (int x = cx - R; x <= cx + R; x++) {
      int dx = x - cx, dy = y - cy, d2 = dx * dx + dy * dy;
      if (d2 >= R * R || (unsigned)x >= SW || (unsigned)y >= SH) continue;
      int t = 256 - d2 * 256 / (R * R);
      t = (t * t >> 8) * max >> 8;
      fb[y * SW + x] = ui_mix(fb[y * SW + x], core, t);
    }
}
/* shaded sphere, light from the upper left */
static void sphere(int cx, int cy, int r, uint16_t dark, uint16_t light) {
  for (int y = cy - r; y <= cy + r; y++)
    for (int x = cx - r; x <= cx + r; x++) {
      int dx = x - cx, dy = y - cy;
      if (dx * dx + dy * dy > r * r || (unsigned)x >= SW || (unsigned)y >= SH) continue;
      int lx = x - (cx - r / 3), ly = y - (cy - r / 3);
      int t = 256 - (lx * lx + ly * ly) * 256 / (4 * r * r + 1);
      if (t < 0) t = 0;
      fb[y * SW + x] = ui_mix(dark, light, t);
    }
}

static void draw_orb(int f, const char *text) {
  static const int8_t cs[16] = {100, 92, 71, 38, 0, -38, -71, -92, -100, -92, -71, -38, 0, 38, 71, 92};
  gfx_clear(RGB(0, 0, 0));
  const int cx = SW / 2, cy = 48;
  int r = f < 30 ? 22 * f / 30 : 22 + (((f - 30) % 24) < 12 ? (f - 30) % 24 : 24 - (f - 30) % 24) / 6;
  if (r > 0) {
    glow(cx, cy, r * 2 + 8, RGB(60, 170, 20), 150);
    sphere(cx, cy, r, RGB(10, 70, 8), RGB(200, 255, 120));
  }
  if (f >= 20) /* orbiting sparks */
    for (int k = 0; k < 8; k++) {
      int a = (f + k * 2) & 15, rad = r + 10 + k / 2;
      int x = cx + cs[(a + 4) & 15] * rad / 100, y = cy + cs[a] * rad / 100 * 7 / 10;
      gfx_rect(x - 1, y - 1, 2 + k / 4, 2 + k / 4, ui_mix(RGB(0, 0, 0), RGB(170, 255, 90), 40 + k * 30));
    }
  if (f >= 36) {
    int fade = (f - 36) * 24; if (fade > 256) fade = 256;
    gfx_text_s(text_x(text, 2), 88, text, ui_mix(RGB(0, 0, 0), RGB(190, 255, 120), fade), 2);
    int w = (SW - 40) * (f - 36 > 40 ? 40 : f - 36) / 40;
    gfx_rect((SW - w) / 2, 108, w, 1, ui_mix(RGB(0, 0, 0), RGB(80, 200, 30), fade));
  }
}

static void draw_handheld(int f, const char *text) {
  gfx_clear(RGB(232, 232, 236));
  int y = f < 28 ? -16 + f * f * 68 / (28 * 28) : 52;
  if (f >= 28 && f < 34) y -= (f < 31 ? f - 27 : 34 - f); /* tiny bounce on landing */
  gfx_text_s(text_x(text, 2) + 1, y + 1, text, RGB(190, 190, 198), 2);
  gfx_text_s(text_x(text, 2), y, text, RGB(40, 40, 64), 2);
  if (f >= 34) {
    int w = 80 * (f - 34 > 20 ? 20 : f - 34) / 20;
    gfx_rect((SW - w) / 2, 74, w, 2, RGB(236, 55, 80));
  }
}

static void draw_terminal(int f, const char *text) {
  static char lines[4][24];
  strcpy(lines[0], "SPRIG BIOS V1.0");
  strcpy(lines[1], "MEMORY ....... OK");
  strcpy(lines[2], sd_present() ? "SD CARD ...... OK" : "SD CARD ...... NONE");
  strcpy(lines[3], "BOOTING...");
  const uint16_t g = RGB(60, 255, 100);
  gfx_clear(RGB(0, 0, 0));
  int budget = f * 3, y = 6;
  for (int i = 0; i < 4; i++) {
    int n = (int)strlen(lines[i]); if (budget < n) n = budget;
    char b[24]; memcpy(b, lines[i], (size_t)n); b[n] = 0;
    gfx_text(6, y, b, g);
    if (n < (int)strlen(lines[i]) || i == 3) { if (((f >> 2) & 1) && budget >= 0) gfx_rect(6 + 6 * n, y, 5, 7, g); }
    budget -= (int)strlen(lines[i]); if (budget < 0) break;
    y += 10;
  }
  if (f >= 62) gfx_text_s(text_x(text, 2), 76, text, g, 2);
}

static bool load_image(void) { /* /BOOT.RAW on the SD card, straight into the frame buffer */
  fs_use(DEV_SD);
  if (!sd_present() || !fs_ready()) return false;
  FsEntry e;
  if (!fs_find(0, "BOOT.RAW", &e) || e.dir || e.size < SW * SH * 2u) return false;
  return fs_read(&e, 0, fb, SW * SH * 2u) == SW * SH * 2u;
}


/* ---- SD CLIP: /BOOT.VID = 16-byte header + raw RGB565 frames, streamed one frame at a time (no extra RAM).
 *   0  "SPBV"            4  version (1)        5  mode: 0 = 160x128 frames, 1 = 80x64 frames shown pixel-doubled
 *   6  frames (u16 LE)   8  fps 1..30          9..15 reserved
 * Mode 1 is a quarter of the size (10 KB a frame), so it reads faster off the card. Limits: 600 frames. */
#define CLIP_HDR 16u
#define CLIP_MAX_FRAMES 600

static bool clip_header(const FsEntry *e, uint8_t *mode, int *frames, int *fps) {
  uint8_t h[CLIP_HDR];
  if (fs_read(e, 0, h, CLIP_HDR) != CLIP_HDR) return false;
  if (h[0] != 'S' || h[1] != 'P' || h[2] != 'B' || h[3] != 'V' || h[4] != 1 || h[5] > 1) return false;
  int n = h[6] | (h[7] << 8), f = h[8];
  if (n < 1 || n > CLIP_MAX_FRAMES || f < 1 || f > 30) return false;
  uint32_t fsz = h[5] ? 80u * 64u * 2u : (uint32_t)SW * SH * 2u;
  if (e->size < CLIP_HDR + (uint32_t)n * fsz) return false; /* truncated copy */
  *mode = h[5]; *frames = n; *fps = f;
  return true;
}

/* one frame into fb; mode 1 is read into the tail of fb and widened in place, top to bottom (never overwrites unread pixels) */
static bool clip_frame(const FsEntry *e, uint8_t mode, int k) {
  if (mode == 0) {
    uint32_t sz = (uint32_t)SW * SH * 2u;
    return fs_read(e, CLIP_HDR + (uint32_t)k * sz, fb, sz) == sz;
  }
  uint16_t *src = fb + (SW * SH - 80 * 64);
  uint32_t sz = 80u * 64u * 2u;
  if (fs_read(e, CLIP_HDR + (uint32_t)k * sz, src, sz) != sz) return false;
  for (int y = 0; y < 64; y++) {
    uint16_t line[80], *d = fb + y * 2 * SW;
    memcpy(line, src + y * 80, sizeof line);
    for (int x = 0; x < 80; x++) d[2 * x] = d[2 * x + 1] = line[x];
    memcpy(d + SW, d, SW * 2);
  }
  return true;
}

static bool play_clip(void) { /* true = a clip was played (even if cut short); false = nothing shown, caller falls back */
  fs_use(DEV_SD);
  if (!sd_present() || !fs_ready()) return false;
  FsEntry e; uint8_t mode; int n, fps;
  if (!fs_find(0, "BOOT.VID", &e) || e.dir || !clip_header(&e, &mode, &n, &fps)) return false;
  int total = (n * 30 + fps - 1) / fps; /* screen frames at 30 fps */
  int last = -1;
  for (int f = 0; f < total; f++) {
    int k = f * fps / 30; if (k >= n) k = n - 1;
    if (k != last) {
      if (!clip_frame(&e, mode, k)) return last >= 0; /* card pulled / read error: stop; nothing drawn yet = fall back */
      last = k;
    }
    if (!os_frame()) break;
    if (f > 6 && pressed) break; /* any button skips */
  }
  return true;
}

static void chime(int style, int f) {
  if (!cfg.chime) return;
  switch (style) {
    case BOOT_THEME: { static const int n[] = {523, 659, 784, 1047}; if (f >= 8 && f < 32 && (f - 8) % 6 == 0) audio_beep(n[(f - 8) / 6], 120); } break;
    case BOOT_ORB: if (f == 2) audio_beep(98, 450); else if (f == 30) audio_beep(659, 120); else if (f == 38) audio_beep(988, 320); break;
    case BOOT_HANDHELD: if (f == 28) audio_beep(1319, 90); else if (f == 32) audio_beep(1760, 240); break;
    case BOOT_TERMINAL: if (f == 1) audio_beep(1200, 40); else if (f == 62) audio_beep(880, 100); else if (f == 67) audio_beep(1320, 160); break;
    case BOOT_SD_IMAGE: if (f >= 4 && f < 22 && (f - 4) % 6 == 0) audio_beep(523 + 130 * ((f - 4) / 6), 100); break;
  }
}

void boot_play(int style, const char *text, bool preview) {
  (void)preview;
  if (style == BOOT_NONE) return;
  if (style < 0 || style >= BOOT_COUNT) style = BOOT_THEME;
  if (!text || !text[0]) text = "SPRIG OS";
  if (style == BOOT_SD_CLIP) {
    if (play_clip()) { os_clear_exit(); return; }
    style = BOOT_SD_IMAGE; /* no usable /BOOT.VID: try the still picture, then the theme splash */
  }
  bool img = style == BOOT_SD_IMAGE && load_image();
  if (style == BOOT_SD_IMAGE && !img) style = BOOT_THEME; /* no card / no BOOT.RAW: fall back */
  static const uint8_t frames[BOOT_COUNT] = {60, 84, 70, 84, 60, 60, 0}; /* [BOOT_SD_CLIP] is never used: it plays above or becomes SD_IMAGE */
  for (int f = 0; f < frames[style]; f++) {
    chime(style, f);
    switch (style) {
      case BOOT_THEME: ui_splash(f, text); break;
      case BOOT_ORB: draw_orb(f, text); break;
      case BOOT_HANDHELD: draw_handheld(f, text); break;
      case BOOT_TERMINAL: draw_terminal(f, text); break;
      default: break; /* SD_IMAGE: the picture is already in fb */
    }
    if (!os_frame()) break;
    if (f > 6 && pressed) break; /* any button skips */
  }
  os_clear_exit();
}
