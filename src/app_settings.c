/* SETTINGS: theme, boot screen + boot text, volume, backlight, speaker limit, backlight limit, boot chime, CPU speed,
 * SD card status, reset. W/S pick a row, A/D change it (the theme previews live), L activates. Everything is saved
 * automatically (see settings.c), and again when you leave.
 *
 * BOOT TEXT: L starts editing.  W/S change the letter, A/D move the cursor, K resets to "SPRIG OS", L finishes. */
#include "sprig.h"
#include "fs.h"
#include "sd.h"
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"

enum { R_THEME, R_BOOT, R_BOOTTEXT, R_VOLUME, R_BRIGHT, R_SPK, R_BL, R_CHIME, R_SPEED, R_SD, R_RESET, R_COUNT };
#define VIS 8 /* rows on screen at once */

static const char *const boot_names[BOOT_COUNT] = {"THEME", "ORB", "HANDHELD", "TERMINAL", "SD IMAGE", "SD CLIP", "NONE"};
static const char charset[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-.!?:+*#/";

static void bar(int x, int y, int v, uint16_t on) {
  for (int i = 0; i < 10; i++) gfx_rect(x + i * 8, y, 6, 7, i < v ? on : C_PANEL);
}
static void rtext(int y, const char *s, uint16_t c) { gfx_text(SW - 8 - 6 * (int)strlen(s), y, s, c); }
static int cs_idx(char c) { const char *p = c ? strchr(charset, c) : NULL; return p ? (int)(p - charset) : 0; }

void app_settings(void) {
  int sel = 0, top = 0, frame = 0, reset_arm = 0;
  char msg[28] = "";
  uint32_t msg_until = 0;
  bool sd_ok = sd_present();
  bool editing = false; int cur = 0; char tx[BOOT_TEXT_MAX + 1] = "";
  while (os_frame()) {
    frame++;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    int dx = ((pressed & BM(B_D)) ? 1 : 0) - ((pressed & BM(B_A)) ? 1 : 0);
    bool act = (pressed & BM(B_L)) != 0;

    if (editing) { /* ---- boot text editor ---- */
      int ci = cs_idx(tx[cur]), n = (int)sizeof charset - 1;
      if (pressed & BM(B_W)) { ci = (ci + 1) % n; tx[cur] = charset[ci]; audio_beep(900 + 20 * ci, 20); }
      if (pressed & BM(B_S)) { ci = (ci + n - 1) % n; tx[cur] = charset[ci]; audio_beep(900 + 20 * ci, 20); }
      if (dx) { cur += dx; if (cur < 0) cur = 0; if (cur >= BOOT_TEXT_MAX) cur = BOOT_TEXT_MAX - 1; }
      if (pressed & BM(B_K)) { memset(tx, ' ', BOOT_TEXT_MAX); memcpy(tx, "SPRIG OS", 8); cur = 0; }
      if (act) {
        int e = BOOT_TEXT_MAX; while (e > 0 && tx[e - 1] == ' ') e--;
        memset(cfg.boot_text, 0, sizeof cfg.boot_text); memcpy(cfg.boot_text, tx, (size_t)e);
        settings_clamp_backlight(); /* sanitize: empty name becomes SPRIG OS */
        editing = false; audio_beep(1047, 80);
        snprintf(msg, sizeof msg, "BOOT TEXT SAVED"); msg_until = now + 1500;
      }
    } else {
      if ((pressed & BM(B_W)) && sel > 0) { sel--; reset_arm = 0; }
      if ((pressed & BM(B_S)) && sel < R_COUNT - 1) { sel++; reset_arm = 0; }
      switch (sel) {
        case R_THEME:
          if (dx) { cfg.theme = (uint8_t)((cfg.theme + theme_count + dx) % theme_count); theme_set(cfg.theme); audio_beep(660 + 40 * cfg.theme, 30); }
          break;
        case R_BOOT:
          if (dx) { cfg.boot = (uint8_t)((cfg.boot + BOOT_COUNT + dx) % BOOT_COUNT); audio_beep(700 + 60 * cfg.boot, 30); }
          if (act) { boot_play(cfg.boot, cfg.boot_text, true); pressed = 0; }
          break;
        case R_BOOTTEXT:
          if (act) {
            memset(tx, ' ', BOOT_TEXT_MAX); memcpy(tx, cfg.boot_text, strlen(cfg.boot_text)); tx[BOOT_TEXT_MAX] = 0;
            cur = 0; editing = true;
          }
          break;
        case R_VOLUME:
          if (dx) { audio_set_volume(audio_get_volume() + dx); audio_beep(660, 60); }
          break;
        case R_BRIGHT:
          if (dx) {
            int mx = cfg.bl_limit ? BL_LIMIT_LEVEL : 10, b = cfg.bright + dx;
            if (b < 1) b = 1;
            if (b > mx) b = mx;
            cfg.bright = (uint8_t)b; gfx_set_brightness(b);
          }
          break;
        case R_SPK: /* speaker limit: ON = quieter peak, easy on AAA cells; OFF = full output (best on USB power) */
          if (dx || act) { cfg.spk_limit ^= 1; audio_set_limit(cfg.spk_limit); audio_beep(880, 150); }
          break;
        case R_BL: /* backlight limit: ON caps BRIGHT at BL_LIMIT_LEVEL */
          if (dx || act) { cfg.bl_limit ^= 1; settings_clamp_backlight(); gfx_set_brightness(cfg.bright);
            if (cfg.bl_limit) { snprintf(msg, sizeof msg, "BRIGHT CAPPED AT %d", BL_LIMIT_LEVEL); msg_until = now + 1800; } }
          break;
        case R_CHIME:
          if (dx || act) { cfg.chime ^= 1; if (cfg.chime) audio_beep(1047, 120); }
          break;
        case R_SPEED: /* 125 MHz (default, cool, easy on the batteries) or the 200 MHz overclock; read once at boot */
          if (dx || act) { cfg.fast ^= 1; snprintf(msg, sizeof msg, "%s", "TAKES EFFECT AT REBOOT"); msg_until = now + 2500; }
          break;
        case R_SD:
          if (act) { /* rescan: picks up a card that was inserted or swapped (not while a computer has it mounted) */
            if (os_usb_linked()) snprintf(msg, sizeof msg, "UNPLUG USB TO RESCAN");
            else { sd_ok = fs_attach(DEV_SD); snprintf(msg, sizeof msg, "%s", sd_ok ? "SD CARD READY" : sd_present() ? fs_why() : "NO SD CARD FOUND"); }
            msg_until = now + 2000;
          }
          break;
        case R_RESET:
          if (act) {
            if (!reset_arm) reset_arm = 1;
            else { settings_defaults(); reset_arm = 0; snprintf(msg, sizeof msg, "RESET TO DEFAULTS"); msg_until = now + 2000; audio_beep(440, 80); }
          }
          break;
      }
      if (sel != R_RESET) reset_arm = 0;
    }

    if (sel < top) top = sel;
    if (sel >= top + VIS) top = sel - VIS + 1;

    gfx_clear(C_BG);
    ui_header("SETTINGS");
    char b[32];
    for (int k = 0; k < VIS && top + k < R_COUNT; k++) {
      int i = top + k, y = 17 + k * 12;
      bool on = i == sel;
      if (on) { gfx_rect(1, y - 2, SW - 6, 11, C_SEL); gfx_text(3, y, ">", C_ACC2); }
      uint16_t lc = on ? C_FG : C_DIM;
      switch (i) {
        case R_THEME: {
          gfx_text(11, y, "THEME", lc);
          const char *nm = theme->name;
          int x = SW - 10 - 6 * ((int)strlen(nm) + 4);
          gfx_text(x, y, on ? "<" : " ", C_ACC2); gfx_text(x + 12, y, nm, C_ACC2);
          gfx_text(x + 12 + 6 * (int)strlen(nm) + 6, y, on ? ">" : " ", C_ACC2);
        } break;
        case R_BOOT: gfx_text(11, y, "BOOT SCREEN", lc); rtext(y, boot_names[cfg.boot], C_ACC2); break;
        case R_BOOTTEXT:
          gfx_text(11, y, "BOOT TEXT", lc);
          if (editing) {
            int x0 = SW - 8 - 6 * BOOT_TEXT_MAX;
            gfx_rect(x0 - 1, y - 1, 6 * BOOT_TEXT_MAX + 2, 9, C_PANEL);
            for (int c = 0; c < BOOT_TEXT_MAX; c++) {
              if (c == cur && (frame >> 2) & 1) gfx_rect(x0 + c * 6, y - 1, 6, 9, C_ACC);
              char s1[2] = {tx[c], 0}; gfx_text(x0 + c * 6, y, s1, c == cur ? C_BG : C_ACC2);
            }
          } else rtext(y, cfg.boot_text, C_ACC2);
          break;
        case R_VOLUME: gfx_text(11, y, "VOLUME", lc); bar(70, y, audio_get_volume(), C_ACC); break;
        case R_BRIGHT: gfx_text(11, y, "BRIGHT", lc); bar(70, y, cfg.bright, C_ACC2); break;
        case R_SPK: gfx_text(11, y, "SPEAKER LIMIT", lc); rtext(y, cfg.spk_limit ? "ON" : "OFF", cfg.spk_limit ? C_GOOD : C_BAD); break;
        case R_BL: gfx_text(11, y, "BACKLIGHT LIMIT", lc); rtext(y, cfg.bl_limit ? "ON" : "OFF", cfg.bl_limit ? C_GOOD : C_BAD); break;
        case R_CHIME: gfx_text(11, y, "BOOT CHIME", lc); rtext(y, cfg.chime ? "ON" : "OFF", cfg.chime ? C_GOOD : C_DIM); break;
        case R_SPEED: gfx_text(11, y, "CPU SPEED", lc); rtext(y, cfg.fast ? "200 MHZ" : "125 MHZ", cfg.fast ? C_BAD : C_GOOD); break;
        case R_SD: {
          gfx_text(11, y, "SD CARD", lc);
          if (sd_ok && sd_present()) {
            uint32_t mb = sd_sectors() / 2048u;
            if (mb >= 1024) snprintf(b, sizeof b, "%u.%uGB", (unsigned)(mb >> 10), (unsigned)((mb & 1023) * 10 >> 10));
            else snprintf(b, sizeof b, "%uMB", (unsigned)mb);
            rtext(y, b, C_GOOD);
          } else rtext(y, on ? "L: SCAN" : "NONE", C_DIM);
        } break;
        case R_RESET: gfx_text(11, y, reset_arm ? "L AGAIN TO CONFIRM" : "RESET DEFAULTS", reset_arm ? C_BAD : lc); break;
      }
    }
    if (R_COUNT > VIS) { /* scroll bar */
      int th = 96 * VIS / R_COUNT;
      gfx_rect(SW - 3, 15, 2, 96, C_PANEL);
      gfx_rect(SW - 3, 15 + (96 - th) * top / (R_COUNT - VIS), 2, th, C_ACC);
    }
    if (now < msg_until) { gfx_rect(0, SH - 10, SW, 10, C_PANEL); gfx_rect(0, SH - 10, SW, 1, C_ACC); gfx_text(3, SH - 8, msg, C_FG); }
    else if (editing) ui_footer("W/S CHAR A/D MOVE L OK");
    else if (sel == R_BOOT) ui_footer("A/D PICK  L PREVIEW");
    else if (sel == R_BOOTTEXT) ui_footer("L EDIT NAME");
    else ui_footer("W/S ROW  A/D CHANGE");
  }
  settings_save_now();
  os_clear_exit();
}
