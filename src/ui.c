/* Theme-aware UI chrome: title bars, launcher tiles, splash. Look is chosen by theme->style
 * (diagonal stripes / Mac pinstripes / flat terminal bar / Aqua) plus the colours in theme.c. */
#include "sprig.h"
#include "ui_icons.h"
#include "ui_iconsets.h"
#include <string.h>

uint16_t ui_mix(uint16_t a, uint16_t b, int t) { /* RGB565 blend: t = 0 gives a, 256 gives b */
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((ar + ((br - ar) * t >> 8)) << 11) | ((ag + ((bg - ag) * t >> 8)) << 5) | (ab + ((bb - ab) * t >> 8)));
}

void ui_stripes(int x, int y, int w, int h, int phase) {
  const Theme *t = theme;
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      uint16_t c;
      switch (t->style) {
        case STYLE_PIN: c = (j & 1) ? t->hdr_b : t->hdr_a; break;
        case STYLE_FLAT: c = t->hdr_a; break;
        case STYLE_APP:
        case STYLE_AQUA: c = ui_mix(t->hdr_a, t->hdr_b, h > 1 ? j * 256 / (h - 1) : 0); (void)phase; break;
        default: {
          int p = (((i + j + phase) % 14) + 14) % 14;
          int wid = 3 + (((i + phase + 140) / 14) & 1); /* alternating stripe widths, a bit organic */
          c = p < wid ? t->hdr_a : t->hdr_b;
        }
      }
      gfx_px(x + i, y + j, c);
    }
}

static void vol_bars(int x, int y) {
  int v = (audio_get_volume() + 1) / 2; /* 0..5 bars */
  if (theme->style != STYLE_AQUA && theme->style != STYLE_APP) gfx_rect(x, y, 31, 10, theme->ttl_bg);
  for (int i = 0; i < 5; i++) {
    int bh = 2 + (i * 3) / 2;
    gfx_rect(x + 3 + i * 5, y + 9 - bh, 3, bh, i < v ? theme->ttl_fg : theme->off);
  }
}

void ui_header(const char *tt) {
  const Theme *t = theme;
  ui_stripes(0, 0, SW, 12, 0);
  if (t->style == STYLE_FLAT) { /* terminal: bare bar with a prompt */
    gfx_text(3, 2, ">", t->ttl_fg);
    gfx_text(11, 2, tt, t->ttl_fg);
  } else if (t->style == STYLE_AQUA) { /* Tiger window: red / yellow / green buttons, then the title */
    static const uint16_t btn[3] = {RGB(255, 92, 82), RGB(255, 190, 48), RGB(44, 200, 64)};
    for (int k = 0; k < 3; k++) {
      int cx = 7 + k * 8;
      gfx_rect(cx - 1, 3, 3, 7, t->dark); gfx_rect(cx - 2, 4, 5, 5, t->dark); gfx_rect(cx - 3, 5, 7, 3, t->dark); /* 7px disc, dark rim */
      gfx_rect(cx - 1, 4, 3, 5, btn[k]); gfx_rect(cx - 2, 5, 5, 3, btn[k]);                                          /* 5px colour */
      gfx_px(cx - 1, 5, RGB(255, 255, 255));                                                                          /* gloss */
    }
    gfx_text(32, 2, tt, t->ttl_fg);
  } else if (t->style == STYLE_APP) { /* phone status bar: plain title on a soft gradient */
    gfx_text(6, 2, tt, t->ttl_fg);
  } else {
    gfx_rect(3, 1, (int)strlen(tt) * 6 + 5, 10, t->ttl_bg);
    gfx_text(6, 2, tt, t->ttl_fg);
  }
  vol_bars(SW - 34, 1);
  if (os_usb_linked()) {
    if (t->style != STYLE_APP) gfx_rect(SW - 56, 1, 20, 10, t->ttl_bg);
    gfx_text(SW - 54, 2, "USB", t->good);
  }
  gfx_rect(0, 12, SW, 1, t->style == STYLE_FLAT ? t->hdr_b : t->dark);
}

void ui_footer(const char *t) {
  gfx_rect(0, SH - 10, SW, 10, C_PANEL);
  gfx_rect(0, SH - 10, SW, 1, C_ACC);
  gfx_text(3, SH - 8, t, C_DIM);
}

void ui_icon(int icon, int x, int y, int s, uint16_t c) {
  for (int r = 0; r < 16; r++) {
    uint16_t bits = ui_icon_bits[icon][r];
    for (int i = 0; i < 16; i++)
      if (bits & (0x8000u >> i)) gfx_rect(x + i * s, y + r * s, s, s, c);
  }
}

void ui_icon_set(int set, int icon, int x, int y, bool invert) {
  const uint8_t *p; const uint16_t *pal; int bits = 8;
  if (set >= ICS_AQUA && set < ICS_COUNT) {
    const IconSet *is = &iconset_table[set - ICS_AQUA];
    bits = is->bits; p = is->px + icon * (bits == 8 ? 1024 : 512); pal = is->pal + icon * (bits == 8 ? 64 : 16);
  } else return;
  for (int j = 0; j < 32; j++)
    for (int i = 0; i < 32; i++) {
      uint8_t c;
      if (bits == 8) c = *p++; else { c = (i & 1) ? (*p++ & 15) : (*p >> 4); }
      if (c) gfx_px(x + i, y + j, invert ? (uint16_t)(pal[c] ^ 0xFFFF) : pal[c]);
    }
}
void ui_icon_tiger(int icon, int x, int y) { ui_icon_set(ICS_AQUA, icon, x, y, false); }

/* Aqua selection: rounded glossy blue plate, lighter in the top half like a Tiger gel button. */
static void aqua_plate(int x, int y, int w, int h) {
  const uint16_t top = RGB(190, 220, 255), mid = RGB(112, 170, 245), mid2 = RGB(70, 140, 235), bot = RGB(96, 166, 245), rim = RGB(30, 86, 180);
  for (int j = 0; j < h; j++) {
    uint16_t c = j < h / 2 ? ui_mix(top, mid, j * 256 / (h / 2)) : ui_mix(mid2, bot, (j - h / 2) * 256 / (h - h / 2));
    for (int i = 0; i < w; i++) {
      int ci = i < 4 ? 3 - i : i >= w - 4 ? i - (w - 4) : -1, cj = j < 4 ? 3 - j : j >= h - 4 ? j - (h - 4) : -1;
      if (ci >= 0 && cj >= 0 && ci * ci + cj * cj > 10) continue;               /* round the corners */
      bool edge = i == 0 || j == 0 || i == w - 1 || j == h - 1 || (ci >= 0 && cj >= 0 && ci * ci + cj * cj > 5);
      gfx_px(x + i, y + j, edge ? rim : c);
    }
  }
}

/* Windows 7 hover/selection: pale glass plate, lighter upper half, white inner rim, steel-blue outer rim. */
static void aero_plate(int x, int y, int w, int h) {
  const uint16_t rim = RGB(86, 128, 188), inner = RGB(236, 246, 255);
  for (int j = 0; j < h; j++) {
    uint16_t c = j < h / 2 ? ui_mix(RGB(226, 240, 255), RGB(188, 214, 246), j * 512 / h) : ui_mix(RGB(150, 190, 240), RGB(176, 208, 246), (j - h / 2) * 512 / h);
    for (int i = 0; i < w; i++) {
      int ci = i < 3 ? 2 - i : i >= w - 3 ? i - (w - 3) : -1, cj = j < 3 ? 2 - j : j >= h - 3 ? j - (h - 3) : -1;
      if (ci >= 0 && cj >= 0 && ci * ci + cj * cj > 5) continue;                 /* round the corners */
      bool outer = i == 0 || j == 0 || i == w - 1 || j == h - 1 || (ci >= 0 && cj >= 0 && ci * ci + cj * cj > 2);
      bool in = i == 1 || j == 1 || i == w - 2 || j == h - 2;
      gfx_px(x + i, y + j, outer ? rim : in ? inner : c);
    }
  }
}

/* Marks the selected launcher icon; each theme picks its own look (theme->selfx). Called before the icon is drawn. */
static void sel_mark(int fx, int x, int y, int w, int h) {
  const Theme *t = theme;
  switch (fx) {
    case SEL_GEL: aqua_plate(x, y, w, h); break;
    case SEL_AERO: aero_plate(x, y, w, h); break;
    case SEL_RING: gfx_box(x - 1, y - 1, w + 2, h + 2, t->acc); gfx_box(x, y, w, h, t->acc); break;
    case SEL_INVERT: gfx_rect(x, y, w, h, RGB(0, 0, 0)); break;
    case SEL_BRACKET:
      gfx_rect(x, y, w, h, t->panel);
      for (int k = 0; k < 5; k++) {
        gfx_rect(x + k, y, 1, 1, t->acc2); gfx_rect(x, y + k, 1, 1, t->acc2);
        gfx_rect(x + w - 1 - k, y, 1, 1, t->acc2); gfx_rect(x + w - 1, y + k, 1, 1, t->acc2);
        gfx_rect(x + k, y + h - 1, 1, 1, t->acc2); gfx_rect(x, y + h - 1 - k, 1, 1, t->acc2);
        gfx_rect(x + w - 1 - k, y + h - 1, 1, 1, t->acc2); gfx_rect(x + w - 1, y + h - 1 - k, 1, 1, t->acc2);
      }
      break;
    case SEL_DOTTED:
      for (int i = 0; i < w; i += 2) { gfx_px(x + i, y, t->acc2); gfx_px(x + i, y + h - 1, t->acc2); }
      for (int j = 0; j < h; j += 2) { gfx_px(x, y + j, t->acc2); gfx_px(x + w - 1, y + j, t->acc2); }
      break;
    case SEL_GLOW:
      gfx_box(x - 1, y - 1, w + 2, h + 2, ui_mix(t->bg, t->acc, 80));
      gfx_box(x, y, w, h, ui_mix(t->bg, t->acc, 190)); gfx_box(x + 1, y + 1, w - 2, h - 2, ui_mix(t->bg, t->acc, 70));
      break;
    case SEL_PILL: gfx_rect(x + 8, y + h - 1, w - 16, 2, t->acc); break;
    default: break;
  }
}

/* ---- STYLE_APP: rounded tiles in each app's "real world" brand colour, white glyph on top ---- */
static const uint16_t app_tint[ICON_COUNT] = {
  RGB(255, 30, 30),   /* MEDIA     (video-site red) */
  RGB(236, 55, 80),   /* SPRIG GAMES (Hack Club red) */
  RGB(110, 180, 40),  /* SNAKE     (phone-game green) */
  RGB(240, 110, 30),  /* BREAKOUT  (arcade orange) */
  RGB(255, 149, 0),   /* CALC      (calculator orange) */
  RGB(10, 132, 255),  /* INFO      (blue) */
  RGB(0, 170, 230),   /* TETRIS    (cyan) */
  RGB(70, 72, 84),    /* PONG      (graphite) */
  RGB(255, 69, 58),   /* STOPWATCH (timer red) */
  RGB(255, 45, 110),  /* PIANO     (pink) */
  RGB(175, 82, 222),  /* COLOR     (purple) */
  RGB(30, 144, 255),  /* FILES     (folder blue) */
  RGB(142, 142, 147), /* SETTINGS  (gear grey) */
  RGB(120, 150, 20),  /* GAME BOY  (DMG olive green) */
};
static void round_tile(int x, int y, int w, int h, uint16_t top, uint16_t bot, uint16_t rim) {
  const int R = 6;
  for (int j = 0; j < h; j++) {
    uint16_t c = ui_mix(top, bot, j * 256 / (h - 1));
    for (int i = 0; i < w; i++) {
      int ci = i < R ? R - 1 - i : i >= w - R ? i - (w - R) : -1;
      int cj = j < R ? R - 1 - j : j >= h - R ? j - (h - R) : -1;
      int d2 = (ci >= 0 && cj >= 0) ? ci * ci + cj * cj : 0;
      if (d2 > 30) continue;                                  /* outside the rounded corner */
      bool edge = rim && (i == 0 || j == 0 || i == w - 1 || j == h - 1 || d2 > 19);
      gfx_px(x + i, y + j, edge ? rim : c);
    }
  }
}

void ui_home(int sel, int n, const char *const *names, const uint8_t *icons, int frame, const char *footer) {
  const Theme *t = theme;
  const int cols = 4, tw = 36, th = 36, gx = 3, gy = 3, x0 = 5, y0 = 16;
  const bool aqua = t->style == STYLE_AQUA;
  gfx_clear(C_BG);
  if (t->style == STYLE_PIN) /* Mac desktop dither */
    for (int y = 13; y < SH - 10; y++) for (int x = (y & 1); x < SW; x += 2) gfx_px(x, y, t->off);
  if (aqua) /* Tiger pinstripes */
    for (int y = 13; y < SH - 10; y += 2) gfx_rect(0, y, SW, 1, t->off);
  ui_header("SPRIG OS");
  int srow = sel / cols, first = srow >= 2 ? srow - 1 : 0, rows = (n + cols - 1) / cols;
  if (rows > 2) for (int r = 0; r < rows; r++) gfx_rect(1, y0 + r * 10, 2, 8, (r >= first && r < first + 2) ? C_ACC : C_DIM);
  for (int i = 0; i < n; i++) {
    int row = i / cols;
    if (row < first || row >= first + 2) continue;
    int x = x0 + (i % cols) * (tw + gx), y = y0 + (row - first) * (th + gy);
    if (t->iconset != ICS_NONE) { /* full-colour icons straight on the desktop; the selected one gets this theme's marker */
      int fx = t->selfx, bob = (i == sel && fx != SEL_INVERT && fx != SEL_DOTTED) ? (frame >> 3) & 1 : 0;
      if (i == sel) sel_mark(fx, x, y, tw, th);
      ui_icon_set(t->iconset, icons[i], x + 2, y + 2 + bob, i == sel && fx == SEL_INVERT);
    } else if (t->style == STYLE_APP) {
      uint16_t tint = t->tint ? t->tint : app_tint[icons[i]];
      int bob = i == sel ? (frame >> 3) & 1 : 0;
      if (i == sel) round_tile(x - 1, y - 1, tw + 2, th + 2, t->acc, t->acc, 0); /* selection ring */
      round_tile(x, y, tw, th, ui_mix(tint, RGB(255, 255, 255), 70), ui_mix(tint, RGB(0, 0, 0), 60), 0);
      ui_icon(icons[i], x + 3, y + 4 + bob, 2, ui_mix(tint, RGB(0, 0, 0), 150)); /* soft shadow */
      ui_icon(icons[i], x + 2, y + 2 + bob, 2, RGB(255, 255, 255));
    } else if (aqua) { /* full-colour icons straight on the desktop; the selected one sits on a blue gel plate and bobs */
      int bob = i == sel ? (frame >> 3) & 1 : 0;
      if (i == sel) aqua_plate(x, y, tw, th);
      ui_icon_set(ICS_AQUA, icons[i], x + 2, y + 2 + bob, false);
    } else if (i == sel) {
      int bob = (frame >> 3) & 1;
      gfx_rect(x, y, tw, th, t->acc);
      gfx_box(x, y, tw, th, t->acc2);
      ui_icon(icons[i], x + 2, y + 2 + bob, 2, t->on_acc);
    } else {
      gfx_rect(x, y, tw, th, t->panel);
      gfx_box(x, y, tw, th, t->edge);
      ui_icon(icons[i], x + 2, y + 2, 2, t->icon);
    }
  }
  const char *nm = names[sel];
  int w = (int)strlen(nm) * 12;
  if (!aqua) gfx_rect(0, 95, SW, 17, C_BG); /* keeps the label readable over the Mac dither */
  gfx_text_s((SW - w) / 2 + 1, 98, nm, (aqua || t->style == STYLE_APP) ? t->panel : t->dark, 2);
  gfx_text_s((SW - w) / 2, 97, nm, t->acc2, 2);
  ui_stripes(0, 113, SW, 4, 0);
  ui_footer(footer);
}

void ui_splash(int f, const char *text) {
  gfx_clear(C_BG);
  ui_stripes(0, 0, SW, 30, f * 2);
  ui_stripes(0, SH - 30, SW, 30, -f * 2);
  gfx_rect(0, 30, SW, 2, C_ACC2);
  gfx_rect(0, SH - 32, SW, 2, C_ACC2);
  int len = (int)strlen(text); if (len > BOOT_TEXT_MAX) len = BOOT_TEXT_MAX;
  int chars = (f - 6) / 3; if (chars < 0) chars = 0; if (chars > len) chars = len;
  char buf[BOOT_TEXT_MAX + 1]; memcpy(buf, text, (size_t)len); buf[len] = 0; buf[chars] = 0;
  int x = (SW - 12 * len) / 2;
  gfx_text_s(x + 2, 52 + 2, buf, C_ACC, 2);
  gfx_text_s(x, 52, buf, C_ACC2, 2);
  if (f > 30) gfx_text(SW / 2 - 42, 74, "NATIVE EDITION", C_DIM);
}
