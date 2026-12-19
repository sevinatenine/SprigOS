/* Saved settings: theme, volume, backlight, boot chime, CPU speed. One 4 KB flash sector just below the Sprig drive
 * (SETTINGS_OFFSET), so re-flashing the OS (which only rewrites the firmware pages) keeps them.
 *
 * Saving is debounced: settings_poll() notices a change (including the global volume chords) and writes ~1.5 s
 * after the last one, so holding a volume button doesn't hammer the flash. A write briefly pauses audio. */
#include "sprig.h"
#include "flashdisk.h"
#include <string.h>
#include <stddef.h>
#include "pico/stdlib.h"
#include "pico/flash.h"
#include "hardware/flash.h"

#define MAGIC 0x53474F53u /* "SOGS" */
#define VERSION 4 /* v4: BOOT_SD_CLIP was added before BOOT_NONE, so a v3 record's NONE (5) is read as 6 (see rec_ok / settings_load) */
#define OLD_VERSION 3

#define DEFAULTS {7, 0, 6, 1, 0, 1, 1, BOOT_THEME, "SPRIG OS"} /* backlight 8 of 10 + both limits on: easy on two AAA cells */
Settings cfg = DEFAULTS;
static Settings saved, last;
static uint32_t last_change_ms;
static bool loaded;

static uint32_t sum(const uint8_t *p, int n) { uint32_t a = 0x811C9DC5u; while (n--) a = (a ^ *p++) * 16777619u; return a; }

typedef struct { uint32_t magic; uint8_t ver; Settings s; uint8_t pad[3]; uint32_t chk; } Rec;

static bool rec_ok(const Rec *r) {
  return r->magic == MAGIC && (r->ver == VERSION || r->ver == OLD_VERSION) && r->chk == sum((const uint8_t *)r, (int)offsetof(Rec, chk));
}

static void sanitize(Settings *s) {
  if (s->volume > 10) s->volume = 7;
  if (s->theme >= theme_count) s->theme = 0;
  if (s->bright < 1 || s->bright > 10) s->bright = 8;
  s->chime = s->chime ? 1 : 0;
  s->fast = s->fast ? 1 : 0;
  s->spk_limit = s->spk_limit ? 1 : 0;
  s->bl_limit = s->bl_limit ? 1 : 0;
  if (s->bl_limit && s->bright > BL_LIMIT_LEVEL) s->bright = BL_LIMIT_LEVEL;
  if (s->boot >= BOOT_COUNT) s->boot = BOOT_THEME;
  s->boot_text[BOOT_TEXT_MAX] = 0;
  bool ok = false;
  for (int i = 0; s->boot_text[i]; i++) if (s->boot_text[i] != ' ') ok = true;
  if (!ok) { memset(s->boot_text, 0, sizeof s->boot_text); strcpy(s->boot_text, "SPRIG OS"); }
}
void settings_clamp_backlight(void) { sanitize(&cfg); }

void settings_apply(void) {
  sanitize(&cfg);
  theme_set(cfg.theme);
  audio_set_volume(cfg.volume);
  audio_set_limit(cfg.spk_limit);
  gfx_set_brightness(cfg.bright);
}

bool settings_fast_boot(void) {
  const Rec *r = (const Rec *)(XIP_BASE + SETTINGS_OFFSET);
  return rec_ok(r) && r->s.fast == 1;
}

void settings_load(void) {
  const Rec *r = (const Rec *)(XIP_BASE + SETTINGS_OFFSET);
  Settings d = DEFAULTS;
  cfg = d;
  if (rec_ok(r)) {
    cfg = r->s;
    if (r->ver == OLD_VERSION && cfg.boot >= BOOT_SD_CLIP) cfg.boot++; /* v3 had no SD CLIP: its NONE (5) is now 6 */
  }
  sanitize(&cfg);
  saved = last = cfg;
  loaded = true;
  settings_apply();
}

void settings_defaults(void) {
  Settings d = DEFAULTS;
  cfg = d;
  settings_apply();
}

static struct { uint8_t page[256] __attribute__((aligned(4))); } job;
static void do_write(void *unused) {
  (void)unused;
  flash_range_erase(SETTINGS_OFFSET, 4096);
  flash_range_program(SETTINGS_OFFSET, job.page, 256);
}

void settings_save_now(void) {
  if (!loaded) return;
  cfg.volume = (uint8_t)audio_get_volume();
  sanitize(&cfg);
  if (!memcmp(&cfg, &saved, sizeof cfg)) return;
  Rec r;
  memset(&r, 0, sizeof r);
  r.magic = MAGIC; r.ver = VERSION; r.s = cfg;
  r.chk = sum((const uint8_t *)&r, (int)offsetof(Rec, chk));
  memset(job.page, 0xFF, sizeof job.page);
  memcpy(job.page, &r, sizeof r);
  if (flash_safe_execute(do_write, NULL, 1000) == PICO_OK) saved = cfg;
  else last_change_ms = to_ms_since_boot(get_absolute_time()); /* try again in a moment */
}

void settings_poll(void) {
  if (!loaded) return;
  cfg.volume = (uint8_t)audio_get_volume(); /* the W+I / S+K chords change the volume behind our back */
  uint32_t now = to_ms_since_boot(get_absolute_time());
  if (memcmp(&cfg, &last, sizeof cfg)) { last = cfg; last_change_ms = now; }
  else if (memcmp(&cfg, &saved, sizeof cfg) && now - last_change_ms > 1500) settings_save_now();
}
