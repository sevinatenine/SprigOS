/* File browser for the Sprig drive. One screen, three launcher entries:
 *   FILES         every file; .smf plays, .js runs, anything else shows its info
 *   MEDIA PLAYER  folders + .smf only
 *   SPRIG GAMES   folders + .js only
 *
 * W/S move   L/D open   A back (up a folder)   I info   K delete   J switch Sprig drive / SD card   A+J leave the app
 * The list refreshes by itself when the computer changes the drive over USB. */
#include "sprig.h"
#include "fs.h"
#include "flashdisk.h"
#include "sd.h"
#include "smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"

enum { BR_ALL, BR_MEDIA, BR_JS, BR_GB };
enum { ST_LIST, ST_INFO, ST_DEL, ST_FMT1, ST_FMT2 };

#define MAXE 96     /* entries shown per folder */
#define ROWS 10
#define NAMEW 18    /* characters of file name that fit in a row */
#define MAXDEPTH 8

static FsEntry ents[MAXE];
static int nent;
static uint32_t dir_stack[MAXDEPTH];
static char name_stack[MAXDEPTH][16];

static int cmp(const void *a, const void *b) {
  const FsEntry *x = a, *y = b;
  if (x->dir != y->dir) return x->dir ? -1 : 1; /* folders first */
  return strcasecmp(x->name, y->name);
}

static bool wanted(int mode, const FsEntry *e) {
  if (e->dir || mode == BR_ALL) return true;
  if (mode == BR_GB) return fs_ext(e, "GB") || fs_ext(e, "GBC");
  return fs_ext(e, mode == BR_MEDIA ? "SMF" : "JS");
}

static void load(int mode, uint32_t dir) {
  static FsEntry raw[MAXE];
  int n = fs_list(dir, raw, MAXE);
  nent = 0;
  for (int i = 0; i < n; i++) if (wanted(mode, &raw[i])) ents[nent++] = raw[i];
  qsort(ents, (size_t)nent, sizeof ents[0], cmp);
}

static int find_name(const char *name) {
  for (int i = 0; i < nent; i++) if (!strcasecmp(ents[i].name, name)) return i;
  return -1;
}

static void fmt_size(char *b, size_t n, const FsEntry *e) {
  if (e->dir) snprintf(b, n, "DIR");
  else if (e->size < 1000) snprintf(b, n, "%uB", (unsigned)e->size);
  else if (e->size < 1000u * 1024) snprintf(b, n, "%uK", (unsigned)((e->size + 1023) / 1024));
  else snprintf(b, n, "%u.%uM", (unsigned)(e->size >> 20), (unsigned)(((e->size & 0xFFFFF) * 10) >> 20));
}

static void draw_row(int y, const FsEntry *e, bool sel, int frame) {
  if (sel) gfx_rect(1, y - 1, SW - 5, 10, C_SEL);
  if (e->dir) { gfx_rect(3, y, 4, 2, C_ACC2); gfx_rect(3, y + 2, 9, 6, C_ACC2); }
  else gfx_rect(4, y, 7, 8, fs_ext(e, "SMF") ? C_ACC : fs_ext(e, "JS") ? C_GOOD : (fs_ext(e, "GB") || fs_ext(e, "GBC")) ? C_ACC2 : C_DIM);

  char sz[8]; fmt_size(sz, sizeof sz, e);
  int len = (int)strlen(e->name), off = 0;
  if (sel && len > NAMEW) { /* marquee: pause, scroll to the end, pause */
    int extra = len - NAMEW, ph = (frame / 6) % (extra + 10);
    off = ph < 5 ? 0 : (ph - 5 > extra ? extra : ph - 5);
  }
  char nm[NAMEW + 1];
  strncpy(nm, e->name + off, NAMEW); nm[NAMEW] = 0;
  gfx_text(15, y, nm, sel ? C_FG : C_DIM);
  gfx_text(SW - 7 - 6 * (int)strlen(sz), y, sz, sel ? C_ACC2 : C_DIM);
}

static void dialog(int h) {
  gfx_rect(8, 30, SW - 16, h, C_BG);
  gfx_box(8, 30, SW - 16, h, C_ACC);
  gfx_box(9, 31, SW - 18, h - 2, C_PANEL);
}
static void trunc_name(char *dst, const char *src, int n) { strncpy(dst, src, (size_t)n); dst[n] = 0; }

/* returns a message to show, or NULL if the file was handled */
static const char *open_file(const FsEntry *e) {
  if (fs_ext(e, "SMF") && e->dev == DEV_SD) { /* streamed from the card */
    static SmfHeader hd;
    if (fs_read(e, 0, &hd, sizeof hd) != sizeof hd || !smf_check(&hd)) return "NOT A VALID SMF FILE";
    media_play_sd(e);
    return NULL;
  }
  if (fs_ext(e, "SMF")) {
    const uint8_t *p = fs_map(e);
    if (!p) return "NOT IN ONE PIECE: RECOPY";
    if (!smf_check(p)) return "NOT A VALID SMF FILE";
    media_play_file(p);
    return NULL;
  }
  if (fs_ext(e, "JS")) {
    int r = js_run_file(e);
    return r == 0 ? NULL : r == -1 ? "JS ENGINE NOT LINKED" : r == -2 ? "JS FILE EMPTY/OVER 32K" : "OUT OF MEMORY";
  }
  if (fs_ext(e, "GB") || fs_ext(e, "GBC")) return gb_run_file(e);
  return "NO APP FOR THIS FILE"; /* not reached: the caller shows the info dialog for other types */
}

static const char *const dev_tag[2] = {"", " SD"}; /* title suffix */

static void browse(int mode, const char *title) {
  int st = ST_LIST, sel = 0, top = 0, depth = 0, frame = 0;
  int dev = FLASH_DRIVE ? DEV_FLASH : DEV_SD;
  if (dev == DEV_SD && !sd_present() && !os_usb_linked()) fs_attach(dev); /* card inserted after boot */
  else fs_use(dev);
  uint32_t cur = 0, gen_seen = fs_gen(), last_change = 0, msg_until = 0;
  bool pending = false, a_chord = false;
  uint8_t prev = held;
  char msg[28] = "";
  FsEntry pick; /* the entry a dialog is about (ents[] may be reloaded under it) */
  bool pick_one = false; uint32_t pick_free = 0; /* info dialog facts, computed once when it opens */

  if (fs_ready()) load(mode, 0);
  else nent = 0;

  while (os_frame()) {
    frame++;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    fs_use(dev); /* other apps (settings, media) may have selected another device meanwhile */
    bool ready = fs_ready();
    bool usb = os_usb_linked();

    /* the computer wrote to the drive: reload once it has been quiet for a moment */
    if (fs_gen() != gen_seen) { gen_seen = fs_gen(); last_change = now; pending = true; }
    if (pending && now - last_change > 400 && st == ST_LIST) {
      char keep[32] = ""; if (nent) strcpy(keep, ents[sel].name);
      if (ready) load(mode, cur); else nent = 0;
      int i = keep[0] ? find_name(keep) : -1;
      sel = i >= 0 ? i : (sel < nent ? sel : (nent ? nent - 1 : 0));
      pending = false;
    }
    if (nent == 0) sel = top = 0;

    /* A alone = back, but not when it is part of the A+J exit chord */
    bool a_up = false;
    if (held & BM(B_A) && held & BM(B_J)) a_chord = true;
    if (!(held & BM(B_A))) { a_up = (prev & BM(B_A)) && !a_chord; a_chord = false; }
    prev = held;

    const char *err = NULL;

    /* J (alone) switches between the Sprig drive and the SD card. Not while A is held: that is the exit chord. */
    if ((pressed & BM(B_J)) && !(held & BM(B_A)) && st == ST_LIST) {
      if (FLASH_DRIVE) dev = dev == DEV_FLASH ? DEV_SD : DEV_FLASH;
      bool ok = (usb && !FLASH_DRIVE) ? (fs_use(dev), fs_ready()) : fs_attach(dev); /* no card re-init while a computer has it */ /* SD: re-initialises the card, so inserting/swapping it just works */
      depth = 0; cur = 0; sel = top = 0; pending = false; gen_seen = fs_gen();
      if (ok) load(mode, 0); else nent = 0;
      if (dev == DEV_SD && !ok) err = sd_present() ? fs_why() : "NO SD CARD FOUND";
      ready = fs_ready();
    }

    /* ------------------------------------------------ drive not readable */
    if (ready && (st == ST_FMT1 || st == ST_FMT2)) st = ST_LIST; /* the computer formatted it for us */
    if (!ready) {
      if (st == ST_LIST) {
        if (dev == DEV_FLASH && disk_ok() && (pressed & BM(B_L))) { if (usb) err = "UNPLUG USB FIRST"; else st = ST_FMT1; }
      } else if (pressed & BM(B_A)) { st = ST_LIST; a_chord = true; }
      else if (st == ST_FMT1 && (pressed & BM(B_L))) st = ST_FMT2;
      else if (st == ST_FMT2 && (pressed & BM(B_K))) {
        if (fs_mkfs()) { cur = 0; depth = 0; load(mode, 0); sel = top = 0; err = "DRIVE FORMATTED"; gen_seen = fs_gen(); pending = false; }
        else err = "FORMAT FAILED";
        st = ST_LIST;
      }
    }

    /* ------------------------------------------------ list */
    if (ready && st == ST_LIST) {
      if ((pressed & BM(B_W)) && sel > 0) sel--;
      if ((pressed & BM(B_S)) && sel < nent - 1) sel++;
      if ((pressed & BM(B_I)) && nent) { pick = ents[sel]; st = ST_INFO; pick_one = !pick.dir && fs_map(&pick); pick_free = fs_free_kb(); }
      if ((pressed & BM(B_K)) && nent) {
        if (usb && dev == DEV_FLASH) err = "UNPLUG USB TO DELETE";
        else { pick = ents[sel]; st = ST_DEL; }
      }
      if (a_up && depth > 0) {
        char from[16]; strcpy(from, name_stack[depth - 1]);
        depth--; cur = depth ? dir_stack[depth - 1] : 0;
        load(mode, cur);
        int i = find_name(from); sel = i >= 0 ? i : 0;
      }
      if ((pressed & (BM(B_L) | BM(B_D))) && nent) {
        FsEntry e = ents[sel];
        if (e.dir) {
          if (e.cluster < 2) err = "BAD FOLDER";
          else if (depth >= MAXDEPTH) err = "FOLDERS TOO DEEP";
          else {
            dir_stack[depth] = e.cluster; trunc_name(name_stack[depth], e.name, 15);
            depth++; cur = e.cluster; load(mode, cur); sel = top = 0;
          }
        } else if (fs_ext(&e, "SMF") || fs_ext(&e, "JS") || fs_ext(&e, "GB") || fs_ext(&e, "GBC")) {
          audio_beep(660, 40);
          err = open_file(&e);
          if (!err) { /* back from the app */
            pressed = 0; prev = held; a_chord = (held & BM(B_A)) != 0; /* a still-down A+J must not count as "back" */
            load(mode, cur); sel = sel < nent ? sel : 0;
          }
        } else { pick = e; st = ST_INFO; pick_one = false; pick_free = fs_free_kb(); }
      }
    }
    /* ------------------------------------------------ dialogs */
    else if (ready && st == ST_INFO) {
      if (pressed & (BM(B_A) | BM(B_L) | BM(B_I))) { st = ST_LIST; if (pressed & BM(B_A)) a_chord = true; }
    } else if (ready && st == ST_DEL) {
      if (pressed & BM(B_A)) { st = ST_LIST; a_chord = true; }
      else if (pressed & BM(B_L)) {
        if (usb && dev == DEV_FLASH) err = "UNPLUG USB TO DELETE";
        else if (fs_delete(&pick)) { err = "DELETED"; load(mode, cur); if (sel >= nent) sel = nent ? nent - 1 : 0; }
        else err = pick.dir ? "FOLDER NOT EMPTY" : "DELETE FAILED";
        st = ST_LIST;
        gen_seen = fs_gen(); pending = false; /* our own write: nothing to reload */
      }
    }
    if (err) { snprintf(msg, sizeof msg, "%s", err); msg_until = now + 2200; }

    /* ------------------------------------------------ draw */
    if (sel < top) top = sel;
    if (sel >= top + ROWS) top = sel - ROWS + 1;

    gfx_clear(C_BG);
    char t[20];
    trunc_name(t, depth ? name_stack[depth - 1] : title, 11);
    strcat(t, dev_tag[dev]);
    ui_header(t);

    if (!ready) {
      if (dev == DEV_SD) {
        gfx_text(6, 24, sd_present() ? "CARD NOT READABLE" : "NO SD CARD", C_BAD);
        gfx_text(6, 38, sd_present() ? fs_why() : "INSERT A MICROSD CARD", C_FG); /* why: EXFAT, READ ERRORS, ... */
        gfx_text(6, 49, "THEN PRESS J AGAIN", C_DIM);
        gfx_text(6, 59, "(J SWITCHES DRIVES)", C_DIM);
      } else {
      gfx_text(6, 24, disk_ok() ? "NO READABLE DRIVE" : "DRIVE DISABLED", C_BAD);
      if (disk_ok()) {
        gfx_text(6, 38, "NEEDS FAT12 FORMAT.", C_FG);
        gfx_text(6, 49, "FORMAT FROM YOUR PC,", C_DIM);
        gfx_text(6, 59, "OR WITH USB UNPLUGGED", C_DIM);
        gfx_text(6, 69, "PRESS L TO FORMAT HERE", C_DIM);
      } else {
        gfx_text(6, 38, "FIRMWARE TOO BIG FOR", C_FG);
        gfx_text(6, 49, "THE 764 KB OS AREA", C_FG);
      }
      }
    } else if (!nent) {
      gfx_text(6, 28, depth ? "FOLDER IS EMPTY" : "NOTHING HERE YET", C_FG);
      if (dev == DEV_SD) {
        gfx_text(6, 42, mode == BR_GB ? "PUT .GB ROMS ON" : mode == BR_JS ? "PUT .JS GAMES ON" : mode == BR_MEDIA ? "PUT .SMF FILES ON" : "PUT FILES ON", C_DIM);
        gfx_text(6, 52, "THE SD CARD (USE YOUR", C_DIM);
        gfx_text(6, 62, "PC'S CARD READER)", C_DIM);
      } else {
      gfx_text(6, 42, "PLUG IN USB AND DRAG", C_DIM);
      gfx_text(6, 52, mode == BR_JS ? "YOUR .JS GAMES ONTO" : mode == BR_MEDIA ? "YOUR .SMF FILES ONTO" : "FILES ONTO", C_DIM);
      gfx_text(6, 62, "THE SPRIG DRIVE", C_DIM);
      }
    } else {
      for (int i = 0; i < ROWS && top + i < nent; i++) draw_row(16 + i * 10, &ents[top + i], top + i == sel, frame);
      if (nent > ROWS) { /* scroll bar */
        int th = 100 * ROWS / nent; if (th < 4) th = 4;
        gfx_rect(SW - 3, 15, 2, 100, C_PANEL);
        gfx_rect(SW - 3, 15 + (100 - th) * top / (nent - ROWS), 2, th, C_ACC);
      }
    }

    char b[32], n[26];
    if (st == ST_INFO) {
      dialog(70);
      trunc_name(n, pick.name, 22); gfx_text(14, 36, n, C_ACC2);
      if (pick.dir) gfx_text(14, 48, "FOLDER", C_FG);
      else {
        snprintf(b, sizeof b, "SIZE  %u BYTES", (unsigned)pick.size); gfx_text(14, 48, b, C_FG);
        snprintf(b, sizeof b, "TYPE  %s", pick.ext[0] ? pick.ext : "-"); gfx_text(14, 58, b, C_FG);
        if (fs_ext(&pick, "SMF")) {
          gfx_text(14, 68, pick_one ? "PLAYABLE: YES" : "PLAYABLE: NO (SPLIT)", pick_one ? C_GOOD : C_BAD);
        }
      }
      const char *dn = dev == DEV_SD ? "CARD" : "DRIVE";
      if (pick_free == 0xFFFFFFFFu) snprintf(b, sizeof b, "%s FREE ?", dn);
      else if (pick_free >= 10240) snprintf(b, sizeof b, "%s FREE %uM", dn, (unsigned)(pick_free >> 10));
      else snprintf(b, sizeof b, "%s FREE %uK", dn, (unsigned)pick_free);
      gfx_text(14, 80, b, C_DIM);
      gfx_text(14, 90, "ANY KEY: CLOSE", C_DIM);
    } else if (st == ST_DEL) {
      dialog(56);
      gfx_text(14, 36, pick.dir ? "DELETE FOLDER?" : "DELETE FILE?", C_BAD);
      trunc_name(n, pick.name, 22); gfx_text(14, 48, n, C_FG);
      gfx_text(14, 62, "L: YES, DELETE", C_FG);
      gfx_text(14, 72, "A: CANCEL", C_DIM);
    } else if (st == ST_FMT1 || st == ST_FMT2) {
      dialog(56);
      gfx_text(14, 36, st == ST_FMT1 ? "FORMAT THE DRIVE?" : "REALLY ERASE ALL?", C_BAD);
      gfx_text(14, 48, "ALL FILES ARE LOST", C_FG);
      gfx_text(14, 62, st == ST_FMT1 ? "L: CONTINUE" : "K: YES, FORMAT", C_FG);
      gfx_text(14, 72, "A: CANCEL", C_DIM);
    }

    if (now < msg_until) {
      gfx_rect(0, SH - 10, SW, 10, C_PANEL); gfx_rect(0, SH - 10, SW, 1, C_BAD);
      gfx_text(3, SH - 8, msg, C_BAD);
    } else ui_footer(FLASH_DRIVE ? "L OPEN I INFO K DEL J SD" : "L OPEN I INFO K DEL J SCAN");
  }
}

void app_files(void) { browse(BR_ALL, "FILES"); }
void app_media(void) { browse(BR_MEDIA, "MEDIA PLAYER"); }
void app_js(void) { browse(BR_JS, "SPRIG GAMES"); }
void app_gb(void) { browse(BR_GB, "GAME BOY"); }
