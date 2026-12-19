#include "sprig.h"
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/vreg.h"
#include "hardware/clocks.h"
#include "tusb.h"
#include "flashdisk.h"
#include "fs.h"
#include "sd.h"

#define FRAME_US 33333 /* 30 fps. Flush is blocking (~11 ms), see README for DMA/60fps notes */

uint8_t held, pressed;
static uint8_t old_held;
static bool want_exit, chords_on = true;
static uint64_t next_frame, vol_overlay_until;
static const uint8_t pins[B_COUNT] = {5, 7, 6, 8, 12, 14, 13, 15}; /* W S A D I K J L */

static void poll(void) {
  uint8_t n = 0;
  for (int i = 0; i < B_COUNT; i++) if (!gpio_get(pins[i])) n |= 1u << i;
  old_held = held; held = n; pressed = n & ~old_held;
}
/* USB needs servicing every few ms or the drive crawls, so os_frame() pumps it through the idle time
 * between frames (and disk_poll() writes cached data to flash once the computer stops writing). */
static void (*idle_hook)(void);
void os_set_idle(void (*fn)(void)) { idle_hook = fn; }
static inline void service(void) { tud_task(); disk_poll(); sd_poll(); settings_poll(); if (idle_hook) idle_hook(); }
bool os_usb_linked(void) { return tud_mounted() && !tud_suspended(); }

static bool chord_edge(uint8_t m) { return (held & m) == m && (old_held & m) != m; }

static void draw_volume(void) {
  int v = audio_get_volume();
  gfx_rect(20, 52, 120, 24, C_BG); gfx_box(20, 52, 120, 24, C_ACC);
  gfx_text(26, 56, "VOLUME", C_FG);
  for (int i = 0; i < 10; i++)
    gfx_rect(26 + i * 11, 66, 9, 6, i < v ? C_ACC : C_DIM);
}

bool os_frame(void) { return os_frame_ex(true); }

bool os_frame_ex(bool flush) {
  uint64_t now = time_us_64();
  if (flush) {
    if (now < vol_overlay_until) draw_volume();
    gfx_flush();
  }
  service();
  now = time_us_64();
  if (now > next_frame + 50000) next_frame = now;       /* fell behind: resync */
  else for (;;) { /* wait for the next frame asleep (WFE) instead of spinning: the core was running flat out between frames */
    service();
    uint64_t t = time_us_64();
    if (t >= next_frame) break;
    uint64_t left = next_frame - t, nap = idle_hook ? 40 : 250; /* media streaming needs to be called often */
    sleep_us(left < nap ? left : nap);
  }
  next_frame += FRAME_US;

  poll();
  if (chords_on && chord_edge(BM(B_W) | BM(B_I))) { audio_set_volume(audio_get_volume() + 1); vol_overlay_until = time_us_64() + 1200000; audio_beep(880, 40); }
  if (chords_on && chord_edge(BM(B_S) | BM(B_K))) { audio_set_volume(audio_get_volume() - 1); vol_overlay_until = time_us_64() + 1200000; audio_beep(440, 40); }
  if (chords_on && chord_edge(BM(B_A) | BM(B_J))) want_exit = true;
  return !want_exit;
}

void os_clear_exit(void) { want_exit = false; }
void os_chords(bool on) { chords_on = on; }
void os_show_volume(void) { vol_overlay_until = time_us_64() + 1200000; }

/* ---------------- launcher ---------------- */
typedef struct { const char *name; void (*run)(void); uint8_t icon; } App;
static const App apps[] = {
  {"MEDIA PLAYER", app_media, ICON_MEDIA},
  {"SPRIG GAMES", app_js, ICON_JS},
  {"GAME BOY", app_gb, ICON_GB},
  {"FILES", app_files, ICON_FILES},
  {"SNAKE", app_snake, ICON_SNAKE},
  {"BREAKOUT", app_breakout, ICON_BREAKOUT},
  {"TETRIS", app_tetris, ICON_TETRIS},
  {"PONG", app_pong, ICON_PONG},
  {"CALCULATOR", app_calc, ICON_CALC},
  {"STOPWATCH", app_stopwatch, ICON_STOPWATCH},
  {"PIANO", app_piano, ICON_PIANO},
  {"COLOR PICKER", app_color, ICON_COLOR},
  {"SYSTEM INFO", app_sysinfo, ICON_INFO},
  {"SETTINGS", app_settings, ICON_SETTINGS},
};
#define NAPPS ((int)(sizeof apps / sizeof apps[0]))

static void launcher(void) {
  const char *names[NAPPS]; uint8_t icons[NAPPS];
  for (int i = 0; i < NAPPS; i++) { names[i] = apps[i].name; icons[i] = apps[i].icon; }
  int sel = 0, frame = 0;
  char foot[40];
  for (;;) {
    want_exit = false; chords_on = true; /* leaving an app lands here */
    os_frame();
    frame++;
    if ((pressed & BM(B_A)) && sel % 4 > 0) sel--;
    if ((pressed & BM(B_D)) && sel % 4 < 3 && sel + 1 < NAPPS) sel++;
    if ((pressed & BM(B_W)) && sel >= 4) sel -= 4;
    if ((pressed & BM(B_S)) && sel + 4 < NAPPS) sel += 4;
    if (pressed & (BM(B_L) | BM(B_I))) {
      audio_beep(660, 50);
      apps[sel].run();
      pressed = 0; continue; /* keep held so a still-down A+J isn't a new chord */
    }
    snprintf(foot, sizeof foot, "%s", os_usb_linked() ? "USB DRIVE LINKED  L OPEN" : "WASD MOVE   L OPEN");
    ui_home(sel, NAPPS, names, icons, frame, foot);
  }
}

int main(void) {
  /* Power: the RP2040 draws roughly 40% more at 200 MHz / 1.15 V than at its stock 125 MHz / 1.10 V, and on two AAA cells
   * that sag is what dims the backlight when the speaker kicks in. So 125 MHz is the default; SETTINGS > CPU SPEED
   * turns the 200 MHz overclock back on (takes effect at the next boot). */
  if (settings_fast_boot()) {
    vreg_set_voltage(VREG_VOLTAGE_1_15);
    sleep_ms(2);
    set_sys_clock_khz(200000, true);
  }
  stdio_init_all();
  for (int i = 0; i < B_COUNT; i++) { gpio_init(pins[i]); gpio_set_dir(pins[i], GPIO_IN); gpio_pull_up(pins[i]); }
  gfx_init();
  audio_init();
  settings_load(); /* theme, volume, backlight from flash (defaults on first boot) */
  /* The USB drive and the file browser use the microSD card. (FLASH_DRIVE 1 in flashdisk.h brings back the old flash drive.) */
  fs_attach(DEV_SD);
#if FLASH_DRIVE
  fs_use(DEV_FLASH);
  if (disk_init() && !fs_mount() && fs_blank()) fs_mkfs();
#endif
  tusb_init(); /* from here the Sprig shows up as a USB drive; os_frame() keeps it serviced */
  next_frame = time_us_64();
  boot_play(cfg.boot, cfg.boot_text, false);
  os_clear_exit();
  launcher();
}