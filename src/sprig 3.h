#pragma once
#include <stdint.h>
#include <stdbool.h>

/* ---------- Hardware map (VERIFY against the Sprig hardware repo/your board) ---------- */
#define PIN_SCK 18
#define PIN_MOSI 19
#define PIN_CS 20
#define PIN_DC 22
#define PIN_RST 26
#define PIN_BL 17
/* microSD slot (SPI mode). SCK/MOSI are shared with the display on SPI0; MISO and CS are the SD card's own.
 * VERIFY these two against your board. */
#define PIN_SD_MISO 16
#define PIN_SD_CS 21
/* Speaker: MAX98357A I2S amplifier. LRCLK is automatically BCLK + 1 (GP11). VERIFY these three pins. */
#define PIN_I2S_DATA 9
#define PIN_I2S_BCLK 10

/* Display tweaks: if the picture is rotated/mirrored/colour-inverted, change these */
#define LCD_MADCTL 0x60
#define LCD_INVERT 0

#define SW 160
#define SH 128
#define RGB(r, g, b) ((uint16_t)((((r)&0xF8) << 8) | (((g)&0xFC) << 3) | ((b) >> 3)))

/* ---------- Themes (runtime-selectable, see theme.c; pick one in SETTINGS) ----------
 * Every colour below is read from the active theme, so apps just keep using C_BG, C_ACC, ... */
enum { STYLE_STRIPE, STYLE_PIN, STYLE_FLAT, STYLE_AQUA, STYLE_APP }; /* title-bar / tile look (AQUA = Mac OS X Tiger, APP = rounded phone-style app icons) */
/* Launcher icon art. ICS_NONE = the old 1-bit glyph on a tile; every other set (AQUA included) comes from
 * ui_iconsets.h (tools/make_iconsets.py) in this exact order, starting at ICS_AQUA. */
enum { ICS_NONE, ICS_AQUA, ICS_TIGER, ICS_OCEAN, ICS_OLDMAC, ICS_TERMINAL, ICS_AMBER, ICS_GAMEBOY, ICS_SYNTH, ICS_IOS, ICS_IOSDARK,
       ICS_XBOX, ICS_STEAM, ICS_DISCORD, ICS_SPOTIFY, ICS_WIN98, ICS_WIN7, ICS_COUNT };
/* How the launcher marks the selected icon */
enum { SEL_PLATE, SEL_GEL, SEL_RING, SEL_INVERT, SEL_BRACKET, SEL_DOTTED, SEL_GLOW, SEL_PILL, SEL_AERO };
typedef struct {
  const char *name;
  uint8_t style;
  uint16_t bg, panel, sel, acc, acc2, fg, dim, good, bad;
  uint16_t dark;          /* darkest colour: stripe gaps, label shadows */
  uint16_t edge, icon;    /* idle tile border / icon colour */
  uint16_t off;           /* unlit volume bars, desktop dither */
  uint16_t on_acc;        /* icon colour on top of an accent-filled tile */
  uint16_t hdr_a, hdr_b;  /* title bar stripe colours */
  uint16_t ttl_bg, ttl_fg;/* title text box */
  uint16_t tint;          /* STYLE_APP only (old 1-bit tiles): 0 = every app gets its own brand colour, else all tiles use this colour */
  uint8_t iconset;        /* ICS_*: which full-colour launcher icon set this theme uses */
  uint8_t selfx;          /* SEL_*: how the selected icon is marked */
} Theme;
extern const Theme *theme;
extern const Theme themes[];
extern const int theme_count;
void theme_set(int i);
#define C_BLACK (theme->dark)
#define C_BG (theme->bg)
#define C_PANEL (theme->panel)
#define C_SEL (theme->sel)
#define C_ACC (theme->acc)
#define C_ACC2 (theme->acc2)
#define C_FG (theme->fg)
#define C_DIM (theme->dim)
#define C_GOOD (theme->good)
#define C_BAD (theme->bad)

/* Buttons: left pad WASD, right pad IJKL */
enum { B_W, B_S, B_A, B_D, B_I, B_K, B_J, B_L, B_COUNT };
#define BM(b) (1u << (b))

/* ---------- gfx ---------- */
extern uint16_t fb[SW * SH];
void gfx_init(void);
void gfx_flush(void);
void gfx_flush_start(void); /* start sending fb by DMA and return; do not draw into fb until gfx_flush_wait() */
void gfx_flush_wait(void);  /* wait for that transfer (cheap no-op if none is running) */
void gfx_clear(uint16_t c);
void gfx_px(int x, int y, uint16_t c);
void gfx_rect(int x, int y, int w, int h, uint16_t c);
void gfx_box(int x, int y, int w, int h, uint16_t c);
void gfx_text_s(int x, int y, const char *s, uint16_t c, int scale);
void gfx_text(int x, int y, const char *s, uint16_t c);
void gfx_set_brightness(int level);  /* backlight 1..10 (PWM) */
void gfx_spi_restore(void);          /* SD driver calls this after it borrows the shared SPI bus */

/* ---------- ui (ui.c) ---------- */
enum { ICON_MEDIA, ICON_JS, ICON_SNAKE, ICON_BREAKOUT, ICON_CALC, ICON_INFO,
       ICON_TETRIS, ICON_PONG, ICON_STOPWATCH, ICON_PIANO, ICON_COLOR, ICON_FILES, ICON_SETTINGS, ICON_GB, ICON_COUNT };
void ui_stripes(int x, int y, int w, int h, int phase); /* diagonal tiger stripes */
void ui_header(const char *title);                      /* striped title bar + volume bars */
void ui_footer(const char *hint);                       /* bottom hint strip */
uint16_t ui_mix(uint16_t a, uint16_t b, int t);         /* blend two RGB565 colours, t = 0..256 */
void ui_icon(int icon, int x, int y, int scale, uint16_t colour);
void ui_icon_tiger(int icon, int x, int y);              /* 32x32 full-colour Aqua icon */
void ui_icon_set(int set, int icon, int x, int y, bool invert); /* 32x32 full-colour icon from icon set ICS_* (invert flips every colour) */
void ui_home(int sel, int n, const char *const *names, const uint8_t *icons, int frame, const char *footer);
void ui_splash(int frame, const char *text);                /* the themed boot screen, frames 0..59 */

/* ---------- audio (runs entirely on core 1) ---------- */
typedef struct { uint16_t f, ms; } Note; /* f = Hz, 0 = rest */
typedef struct {
  const char *name;
  const Note *a; uint16_t na;  /* melody */
  const Note *b; uint16_t nb;  /* bass */
} Song;

void audio_init(void);
void audio_set_volume(int v); /* 0..10 */
int audio_get_volume(void);
void audio_beep(int hz, int ms);
void audio_tone(int hz);      /* sustained tone: call every frame while held; stops ~65 ms after the last call */
void audio_play(const Song *s, bool loop);
void audio_stop(void);
bool audio_playing(void);
const Song *audio_current(void);

/* Streams IMA-ADPCM from flash (SMF1 audio). rate <= 22050. Mixes with synth music/beeps. */
bool audio_pcm_start(const uint8_t *adpcm, uint32_t samples, uint16_t rate, uint32_t start_sample);
bool audio_pcm_start_stream(const uint8_t *ring, uint32_t nblocks, uint32_t samples, uint16_t rate, uint32_t start_sample);
uint32_t audio_pcm_cur_block(void); /* stream mode: block index the decoder is on; refill slots up to cur + nblocks - 2 */
void audio_pcm_stop(void);
void audio_pcm_pause(bool paused);
void audio_set_limit(bool on);                              /* SPEAKER LIMIT (power saver): on = quieter top end */
uint32_t audio_ring_space(void);                            /* JS tune ring: free sample slots */
void audio_ring_push(const int16_t *s, uint32_t n);         /* core 0 only */
void audio_ring_clear(void);
bool audio_pcm_active(void);
uint32_t audio_pcm_pos(void);   /* samples played so far = the master clock for video sync */
uint16_t audio_pcm_level(void); /* recent peak, 0..32767 */

/* ---------- OS ---------- */
extern uint8_t held, pressed; /* button bitmasks, refreshed by os_frame() */
/* Call once per frame at the END of your drawing. Flushes the screen, limits fps,
 * reads buttons, handles global chords. Returns false when the user wants out.
 * Global chords:  W+I = volume up   S+K = volume down   A+J = exit app */
bool os_frame(void);
bool os_frame_ex(bool flush); /* flush=false: pace/poll/service only; caller sends fb itself (gfx_flush_start) */
void os_clear_exit(void); /* call after a nested screen consumed the exit chord */
void os_show_volume(void); /* pop the volume bars up for ~1 s */
void os_chords(bool on);  /* enable/disable the global volume + exit chords (reset to on in the launcher) */
bool os_usb_linked(void);
void os_set_idle(void (*fn)(void)); /* called repeatedly while os_frame() waits for the next frame (media streaming) */ /* true while a computer has the Sprig drive mounted over USB */

/* ---------- apps ---------- */
void app_calc(void);
void app_snake(void);
void app_breakout(void);
void app_sysinfo(void);
void app_media(void);
void app_js(void);
void app_tetris(void);
void app_pong(void);
void app_stopwatch(void);
void app_piano(void);
void app_color(void);
void app_files(void);
void app_settings(void);
void app_gb(void);

/* Implemented by the optional JerryScript glue. Weak stub lives in app_js.c */
int sprig_js_run(const char *src, uint32_t len);

/* ---------- settings (saved in flash, see settings.c) ---------- */
/* Boot screens (see boot.c). SETTINGS > BOOT SCREEN picks one, L previews it, BOOT TEXT edits the name they show. */
enum { BOOT_THEME, BOOT_ORB, BOOT_HANDHELD, BOOT_TERMINAL, BOOT_SD_IMAGE, BOOT_SD_CLIP, BOOT_NONE, BOOT_COUNT };
#define BOOT_TEXT_MAX 12
#define BL_LIMIT_LEVEL 8 /* BACKLIGHT LIMIT on: brightness is capped here (the backlight is the biggest battery drain) */
typedef struct {
  uint8_t volume, theme, bright, chime;
  uint8_t fast;      /* 1 = 200 MHz overclock at next boot */
  uint8_t spk_limit; /* 1 = quieter speaker table (power saver, default), 0 = full-power speaker */
  uint8_t bl_limit;  /* 1 = backlight capped at BL_LIMIT_LEVEL (power saver, default), 0 = full range */
  uint8_t boot;      /* BOOT_* */
  char boot_text[BOOT_TEXT_MAX + 1]; /* name shown by the boot screens, default "SPRIG OS" */
} Settings;
void boot_play(int style, const char *text, bool preview); /* boot.c: plays one boot screen (preview = any key skips) */
extern Settings cfg;
bool settings_fast_boot(void); /* peeks the saved CPU-speed choice; safe before anything else is initialised */
void settings_load(void);      /* read from flash (defaults if blank/corrupt) and apply */
void settings_defaults(void);  /* reset to factory values and apply (saved shortly after) */
void settings_apply(void);     /* push cfg into theme / audio / backlight */
void settings_poll(void);      /* call often: notices changes (incl. volume chords) and saves ~1.5 s after the last one */
void settings_save_now(void);
void settings_clamp_backlight(void); /* applies BACKLIGHT LIMIT to cfg.bright */
