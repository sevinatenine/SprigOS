#include "sprig.h"
#include "fs.h"
#include "flashdisk.h"
#include "sd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <malloc.h>
#include "hardware/clocks.h"
#include "pico/stdlib.h"

/* ======================= CALCULATOR ======================= */
typedef struct { char buf[24]; double acc; char op; bool fresh; } Calc;
static const char *keys[5][4] = {{"C","+-","%","/"},{"7","8","9","*"},{"4","5","6","-"},{"1","2","3","+"},{"0",".","=","<"}};

static double apply(double a, char op, double b) {
  switch (op) { case '+': return a + b; case '-': return a - b; case '*': return a * b; case '/': return b != 0 ? a / b : 0; }
  return b;
}
static void calc_key(Calc *c, const char *k) {
  double v = atof(c->buf);
  if (k[0] >= '0' && k[0] <= '9') {
    if (c->fresh) { c->buf[0] = 0; c->fresh = false; }
    int n = strlen(c->buf);
    if (!strcmp(c->buf, "0")) n = 0;
    if (n < 12) { c->buf[n] = k[0]; c->buf[n + 1] = 0; }
  } else if (k[0] == '.') {
    if (c->fresh) { strcpy(c->buf, "0"); c->fresh = false; }
    if (!strchr(c->buf, '.') && strlen(c->buf) < 12) strcat(c->buf, ".");
  } else if (!strcmp(k, "C")) { strcpy(c->buf, "0"); c->acc = 0; c->op = 0; c->fresh = true; }
  else if (!strcmp(k, "<")) { int n = strlen(c->buf); if (!c->fresh && n > 1) c->buf[n - 1] = 0; else strcpy(c->buf, "0"); }
  else if (!strcmp(k, "+-")) snprintf(c->buf, sizeof c->buf, "%.10g", -v);
  else if (!strcmp(k, "%")) snprintf(c->buf, sizeof c->buf, "%.10g", v / 100);
  else {
    if (c->op && !c->fresh) v = apply(c->acc, c->op, v);
    c->acc = v; snprintf(c->buf, sizeof c->buf, "%.10g", v);
    c->op = k[0] == '=' ? 0 : k[0]; c->fresh = true;
  }
}
void app_calc(void) {
  Calc c = {"0", 0, 0, true}; int cx = 0, cy = 1;
  while (os_frame()) {
    if ((pressed & BM(B_A)) && cx > 0) cx--;
    if ((pressed & BM(B_D)) && cx < 3) cx++;
    if ((pressed & BM(B_W)) && cy > 0) cy--;
    if ((pressed & BM(B_S)) && cy < 4) cy++;
    if (pressed & BM(B_L)) { calc_key(&c, keys[cy][cx]); audio_beep(500 + cx * 80, 20); }
    gfx_clear(C_BG);
    gfx_box(2, 2, SW - 4, 26, C_DIM);
    int w = strlen(c.buf) * 12;
    gfx_text_s(SW - 8 - w, 8, c.buf, C_FG, 2);
    for (int r = 0; r < 5; r++) for (int q = 0; q < 4; q++) {
      int x = 3 + q * 39, y = 32 + r * 19; bool s = (r == cy && q == cx);
      gfx_rect(x, y, 37, 17, s ? C_ACC : C_PANEL);
      const char *k = keys[r][q];
      gfx_text(x + 18 - strlen(k) * 3, y + 5, k, s ? C_BG : C_FG);
    }
  }
}

/* ======================= SNAKE ======================= */
#define GW 26
#define GH 19
#define OY 9
void app_snake(void) {
  static uint8_t sx[GW * GH], sy[GW * GH];
  restart:;
  int len = 4, dx = 1, dy = 0, fx, fy, score = 0, tick = 0, delay = 5; bool dead = false;
  for (int i = 0; i < len; i++) { sx[i] = 8 - i; sy[i] = 9; }
  fx = 18; fy = 9;
  while (os_frame()) {
    if (dead) { if (pressed & BM(B_L)) goto restart; }
    else {
      if ((pressed & (BM(B_W) | BM(B_I))) && dy == 0) { dx = 0; dy = -1; }
      if ((pressed & (BM(B_S) | BM(B_K))) && dy == 0) { dx = 0; dy = 1; }
      if ((pressed & (BM(B_A) | BM(B_J))) && dx == 0) { dx = -1; dy = 0; }
      if ((pressed & (BM(B_D) | BM(B_L))) && dx == 0) { dx = 1; dy = 0; }
      if (++tick >= delay) {
        tick = 0;
        int nx = sx[0] + dx, ny = sy[0] + dy;
        if (nx < 0 || ny < 0 || nx >= GW || ny >= GH) dead = true;
        for (int i = 0; i < len - 1 && !dead; i++) if (sx[i] == nx && sy[i] == ny) dead = true;
        if (dead) audio_beep(120, 300);
        else {
          bool eat = (nx == fx && ny == fy);
          if (eat) { len++; score++; audio_beep(900, 50); if (delay > 2 && score % 5 == 0) delay--; }
          for (int i = len - 1; i > 0; i--) { sx[i] = sx[i - 1]; sy[i] = sy[i - 1]; }
          sx[0] = nx; sy[0] = ny;
          if (eat) for (;;) {
            fx = rand() % GW; fy = rand() % GH; bool ok = true;
            for (int i = 0; i < len; i++) if (sx[i] == fx && sy[i] == fy) ok = false;
            if (ok) break;
          }
        }
      }
    }
    gfx_clear(C_BG);
    char b[24]; snprintf(b, sizeof b, "SCORE %d", score); gfx_text(2, 1, b, C_ACC);
    gfx_box(0, OY - 1, SW, SH - OY + 1, C_DIM);
    gfx_rect(fx * 6 + 1, OY + fy * 6 + 1, 4, 4, C_BAD);
    for (int i = 0; i < len; i++) gfx_rect(sx[i] * 6 + 1, OY + sy[i] * 6 + 1, 4, 4, i ? C_GOOD : C_FG);
    if (dead) { gfx_text_s(36, 50, "GAME OVER", C_BAD, 2); gfx_text(40, 70, "L: RETRY", C_FG); }
  }
}

/* ======================= BREAKOUT ======================= */
void app_breakout(void) {
  bool br[5][10]; int lives, score = 0, left; float bx, by, vx, vy, px; bool serve; float spd = 2.2f;
  const int PW = 26, PY = 118;
  #define RESET_BRICKS() do { for (int r = 0; r < 5; r++) for (int c = 0; c < 10; c++) br[r][c] = true; left = 50; } while (0)
  RESET_BRICKS(); lives = 3; px = 67; serve = true;
  while (os_frame()) {
    if (held & BM(B_A)) px -= 4;
    if (held & BM(B_D)) px += 4;
    if (px < 0) px = 0;
    if (px > SW - PW) px = SW - PW;
    if (serve) {
      bx = px + PW / 2; by = PY - 4;
      if (pressed & BM(B_L)) { serve = false; vx = spd * 0.6f; vy = -spd; }
    } else {
      for (int s = 0; s < 2; s++) {
        bx += vx / 2; by += vy / 2;
        if (bx < 2) { bx = 2; vx = fabsf(vx); }
        if (bx > SW - 2) { bx = SW - 2; vx = -fabsf(vx); }
        if (by < 12) { by = 12; vy = fabsf(vy); }
        if (vy > 0 && by >= PY - 2 && by <= PY + 4 && bx >= px - 2 && bx <= px + PW + 2) {
          vy = -fabsf(vy); vx = ((bx - (px + PW / 2)) / (PW / 2)) * 3.0f; audio_beep(300, 25);
        }
        int cc = ((int)bx - 5) / 15, rr = ((int)by - 14) / 7;
        if (bx >= 5 && by >= 14 && cc < 10 && rr < 5 && br[rr][cc]) {
          br[rr][cc] = false; left--; score += 10; vy = -vy; audio_beep(700 + rr * 100, 30);
        }
        if (by > SH) { lives--; serve = true; audio_beep(150, 200); if (lives <= 0) { RESET_BRICKS(); lives = 3; score = 0; spd = 2.2f; } break; }
      }
      if (left == 0) { RESET_BRICKS(); serve = true; spd += 0.3f; }
    }
    gfx_clear(C_BG);
    char b[32]; snprintf(b, sizeof b, "SCORE %d  LIVES %d", score, lives); gfx_text(2, 2, b, C_ACC);
    for (int r = 0; r < 5; r++) for (int c = 0; c < 10; c++) if (br[r][c])
      gfx_rect(5 + c * 15, 14 + r * 7, 14, 6, RGB(255 - r * 30, 80 + r * 35, 90 + c * 15));
    gfx_rect((int)px, PY, PW, 4, C_FG);
    gfx_rect((int)bx - 1, (int)by - 1, 3, 3, C_ACC);
    if (serve) gfx_text(30, 90, "L: SERVE  A/D: MOVE", C_DIM);
  }
}

/* ======================= SYSTEM INFO ======================= */
extern char __StackLimit, __bss_end__;
void app_sysinfo(void) {
  while (os_frame()) {
    if (pressed & BM(B_L)) audio_beep(880, 250); /* speaker test */
    struct mallinfo mi = mallinfo();
    int ram_total = 264 * 1024;
    int stat = (int)(&__bss_end__ - (char *)0x20000000);
    int heap_total = (int)(&__StackLimit - &__bss_end__);
    int heap_free = heap_total - mi.uordblks;
    char b[40];
    gfx_clear(C_BG);
    ui_header("SYSTEM INFO");
    snprintf(b, sizeof b, "CPU   %lu MHZ", (unsigned long)(clock_get_hz(clk_sys) / 1000000)); gfx_text(4, 18, b, C_FG);
    snprintf(b, sizeof b, "RAM   %d KB", ram_total / 1024); gfx_text(4, 29, b, C_FG);
    snprintf(b, sizeof b, "STATIC %d KB", stat / 1024); gfx_text(4, 40, b, C_FG);
    snprintf(b, sizeof b, "FRAMEBUF %d KB", (int)sizeof fb / 1024); gfx_text(4, 51, b, C_FG);
    snprintf(b, sizeof b, "HEAP FREE %d KB", heap_free / 1024); gfx_text(4, 62, b, C_GOOD);
    int used = ram_total - heap_free;
    gfx_box(4, 74, SW - 8, 10, C_DIM);
    gfx_rect(5, 75, (SW - 10) * used / ram_total, 8, used * 100 / ram_total > 80 ? C_BAD : C_ACC);
    snprintf(b, sizeof b, "MUSIC %s  VOLUME %d/10", audio_playing() ? "ON" : "OFF", audio_get_volume()); gfx_text(4, 89, b, C_FG);
    snprintf(b, sizeof b, "I2S %d/%d/%d", PIN_I2S_DATA, PIN_I2S_BCLK, PIN_I2S_BCLK + 1); gfx_text(4, 100, b, C_DIM);
    static uint32_t free_kb, seen_gen = 0xFFFFFFFFu;
    fs_use(FLASH_DRIVE ? DEV_FLASH : DEV_SD);
    bool rdy = fs_ready();                       /* re-reads the volume if the computer wrote to it */
    if (fs_gen() != seen_gen) { seen_gen = fs_gen(); free_kb = fs_free_kb(); }
    if (rdy) snprintf(b, sizeof b, "SD %uK FREE  USB %s", (unsigned)free_kb, os_usb_linked() ? "ON" : "OFF");
    else snprintf(b, sizeof b, "NO SD CARD  USB %s", os_usb_linked() ? "ON" : "OFF");
    gfx_text(4, 110, b, rdy ? C_FG : C_BAD);
    ui_footer("L: SPEAKER TEST  A+J EXIT");
  }
}


/* ======================= STORAGE HEALTH ======================= */
void app_storage(void) {
  uint32_t last_gen = 0xFFFFFFFFu, free_kb = 0;
  bool ready = false;
  char msg[28] = "SD / USB STATUS";
  uint32_t msg_until = 0;
  while (os_frame()) {
    fs_use(DEV_SD);
    if (pressed & BM(B_L)) {
      if (os_usb_linked()) {
        snprintf(msg, sizeof msg, "EJECT USB TO RESCAN");
      } else {
        gfx_backlight_off(true);
        ready = fs_attach(DEV_SD);
        gfx_backlight_off(false);
        last_gen = 0xFFFFFFFFu;
        snprintf(msg, sizeof msg, "%s", ready ? "CARD READY" : fs_why());
      }
      msg_until = to_ms_since_boot(get_absolute_time()) + 2200;
    }
    if (pressed & BM(B_K)) {
      if (os_usb_linked()) snprintf(msg, sizeof msg, "HOST OWNS CARD");
      else { sd_flush(); snprintf(msg, sizeof msg, "SD WRITE CACHE FLUSHED"); }
      msg_until = to_ms_since_boot(get_absolute_time()) + 1800;
    }
    ready = fs_ready();
    if (ready && fs_gen() != last_gen) { last_gen = fs_gen(); free_kb = fs_free_kb(); }
    gfx_clear(C_BG);
    ui_header("STORAGE HEALTH");
    gfx_text(5, 20, "MICROSD CARD", C_ACC2);
    gfx_text(5, 33, ready ? "STATUS: READY" : "STATUS: NOT READY", ready ? C_GOOD : C_BAD);
    if (sd_present()) {
      uint32_t mb = sd_sectors() / 2048u;
      char b[32];
      if (mb >= 1024) snprintf(b, sizeof b, "SIZE: %lu.%lu GB", (unsigned long)(mb / 1024), (unsigned long)((mb % 1024) * 10 / 1024));
      else snprintf(b, sizeof b, "SIZE: %lu MB", (unsigned long)mb);
      gfx_text(5, 46, b, C_FG);
      if (ready) {
        if (free_kb == 0xFFFFFFFFu) snprintf(b, sizeof b, "FREE: UNKNOWN");
        else if (free_kb >= 1024) snprintf(b, sizeof b, "FREE: %lu MB", (unsigned long)(free_kb / 1024));
        else snprintf(b, sizeof b, "FREE: %lu KB", (unsigned long)free_kb);
        gfx_text(5, 58, b, C_FG);
      }
    } else gfx_text(5, 46, "CHECK CARD / BATTERIES", C_BAD);
    {
      char b[32];
      snprintf(b, sizeof b, "READ/WRITE ERRORS: %lu", (unsigned long)sd_errors());
      gfx_text(5, 72, b, sd_errors() ? C_BAD : C_GOOD);
    }
    gfx_text(5, 86, "USB HOST:", C_FG);
    gfx_text(62, 86, os_usb_linked() ? "CONNECTED" : "NOT MOUNTED", os_usb_linked() ? C_GOOD : C_DIM);
    gfx_text(5, 99, "USB DRIVE = MICROSD", C_DIM);
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now < msg_until) { gfx_rect(0, SH - 20, SW, 10, C_PANEL); gfx_text(4, SH - 18, msg, C_ACC2); }
    ui_footer("L: RESCAN  K: FLUSH  A+J: BACK");
  }
}

/* ======================= TETRIS ======================= */
typedef struct { uint8_t n; int8_t c[4][2]; } Tet; /* n = bounding box size; cells (x,y) at rotation 0 */
static const Tet tets[7] = {
  {4, {{0,1},{1,1},{2,1},{3,1}}}, /* I */
  {2, {{0,0},{1,0},{0,1},{1,1}}}, /* O */
  {3, {{1,0},{0,1},{1,1},{2,1}}}, /* T */
  {3, {{1,0},{2,0},{0,1},{1,1}}}, /* S */
  {3, {{0,0},{1,0},{1,1},{2,1}}}, /* Z */
  {3, {{0,0},{0,1},{1,1},{2,1}}}, /* J */
  {3, {{2,0},{0,1},{1,1},{2,1}}}, /* L */
};
static const uint16_t tet_col[8] = {0, RGB(0,230,230), RGB(240,220,0), RGB(170,60,220), RGB(60,220,60),
                                    RGB(240,50,50), RGB(60,90,240), RGB(255,150,20)};

static void tet_cells(int p, int rot, int x, int y, int out[4][2]) {
  const Tet *t = &tets[p];
  for (int i = 0; i < 4; i++) {
    int cx = t->c[i][0], cy = t->c[i][1];
    for (int r = 0; r < (rot & 3); r++) { int nx = t->n - 1 - cy, ny = cx; cx = nx; cy = ny; }
    out[i][0] = x + cx; out[i][1] = y + cy;
  }
}
static bool tet_fits(uint8_t b[20][10], int p, int rot, int x, int y) {
  int o[4][2]; tet_cells(p, rot, x, y, o);
  for (int i = 0; i < 4; i++) {
    if (o[i][0] < 0 || o[i][0] >= 10 || o[i][1] >= 20) return false;
    if (o[i][1] >= 0 && b[o[i][1]][o[i][0]]) return false;
  }
  return true;
}
static bool tet_rotate(uint8_t b[20][10], int p, int *rot, int dir, int *x, int y) {
  static const int kick[5] = {0, -1, 1, -2, 2};
  int nr = (*rot + dir + 4) & 3;
  for (int i = 0; i < 5; i++)
    if (tet_fits(b, p, nr, *x + kick[i], y)) { *rot = nr; *x += kick[i]; return true; }
  return false;
}
static int tet_next(uint8_t *bag, int *bi) { /* 7-bag randomizer */
  if (*bi >= 7) {
    for (int i = 0; i < 7; i++) bag[i] = i;
    for (int i = 6; i > 0; i--) { int j = rand() % (i + 1); uint8_t t = bag[i]; bag[i] = bag[j]; bag[j] = t; }
    *bi = 0;
  }
  return bag[(*bi)++];
}

/* A/D move  W/L rotate  J rotate back  S/K soft drop  I hard drop */
void app_tetris(void) {
  uint8_t b[20][10], bag[7];
  int bi, cur, nxt, rot, px, py, score, lines, level, tick, das, dasdir;
  bool over;
  srand(time_us_32());
  restart:;
  memset(b, 0, sizeof b);
  bi = 7; score = 0; lines = 0; level = 0; tick = 0; das = 0; dasdir = 0; over = false;
  nxt = tet_next(bag, &bi);
  #define TET_SPAWN() do { cur = nxt; nxt = tet_next(bag, &bi); rot = 0; px = 3; py = 0; \
                           if (!tet_fits(b, cur, rot, px, py)) over = true; } while (0)
  TET_SPAWN();

  while (os_frame()) {
    if (over) { if (pressed & BM(B_L)) goto restart; }
    else {
      int dir = (held & BM(B_A)) ? -1 : ((held & BM(B_D)) ? 1 : 0);
      if (!dir) { das = 0; dasdir = 0; }
      else {
        bool go = false;
        if (dir != dasdir) { dasdir = dir; das = 0; go = true; }
        else { das++; if (das >= 8 && (das - 8) % 3 == 0) go = true; }
        if (go && tet_fits(b, cur, rot, px + dir, py)) px += dir;
      }
      if (pressed & (BM(B_W) | BM(B_L))) tet_rotate(b, cur, &rot, 1, &px, py);
      if (pressed & BM(B_J)) tet_rotate(b, cur, &rot, -1, &px, py);

      bool lock = false, soft = (held & (BM(B_S) | BM(B_K))) != 0;
      if (pressed & BM(B_I)) { while (tet_fits(b, cur, rot, px, py + 1)) { py++; score += 2; } lock = true; }
      else {
        int delay = soft ? 2 : (28 - level * 3 < 3 ? 3 : 28 - level * 3);
        if (++tick >= delay) {
          tick = 0;
          if (tet_fits(b, cur, rot, px, py + 1)) { py++; if (soft) score++; }
          else lock = true;
        }
      }
      if (lock) {
        int o[4][2]; tet_cells(cur, rot, px, py, o);
        for (int i = 0; i < 4; i++) if (o[i][1] >= 0) b[o[i][1]][o[i][0]] = cur + 1;
        int cleared = 0;
        for (int r = 19; r >= 0; r--) {
          bool full = true;
          for (int c = 0; c < 10; c++) if (!b[r][c]) full = false;
          if (full) { for (int k = r; k > 0; k--) memcpy(b[k], b[k - 1], 10); memset(b[0], 0, 10); cleared++; r++; }
        }
        if (cleared) {
          static const int pts[5] = {0, 100, 300, 500, 800};
          score += pts[cleared] * (level + 1); lines += cleared; level = lines / 10;
          audio_beep(660 + cleared * 120, 80);
        } else audio_beep(200, 25);
        tick = 0;
        TET_SPAWN();
      }
    }

    gfx_clear(C_BG);
    gfx_box(49, 3, 62, 122, C_DIM);
    for (int r = 0; r < 20; r++) for (int c = 0; c < 10; c++)
      if (b[r][c]) gfx_rect(50 + c * 6, 4 + r * 6, 5, 5, tet_col[b[r][c]]);
    if (!over) {
      int o[4][2]; tet_cells(cur, rot, px, py, o);
      for (int i = 0; i < 4; i++) if (o[i][1] >= 0) gfx_rect(50 + o[i][0] * 6, 4 + o[i][1] * 6, 5, 5, tet_col[cur + 1]);
    }
    char t[16];
    gfx_text(2, 6, "SCORE", C_DIM);  snprintf(t, sizeof t, "%d", score); gfx_text(2, 16, t, C_FG);
    gfx_text(2, 32, "LINES", C_DIM);  snprintf(t, sizeof t, "%d", lines); gfx_text(2, 42, t, C_FG);
    gfx_text(2, 58, "LEVEL", C_DIM);  snprintf(t, sizeof t, "%d", level + 1); gfx_text(2, 68, t, C_FG);
    gfx_text(2, 92, "W/L ROT", C_DIM); gfx_text(2, 102, "I DROP", C_DIM); gfx_text(2, 112, "S SOFT", C_DIM);
    gfx_text(116, 6, "NEXT", C_DIM);
    { int o[4][2]; tet_cells(nxt, 0, 0, 0, o);
      for (int i = 0; i < 4; i++) gfx_rect(118 + o[i][0] * 6, 22 + o[i][1] * 6, 5, 5, tet_col[nxt + 1]); }
    if (over) {
      gfx_rect(50, 48, 60, 30, C_BG); gfx_box(50, 48, 60, 30, C_BAD);
      gfx_text(53, 54, "GAME OVER", C_BAD); gfx_text(53, 66, "L: RETRY", C_FG);
    }
  }
  #undef TET_SPAWN
}

/* ======================= PONG ======================= */
/* Left paddle W/S, right paddle I/K (2 players) or CPU (1 player). First to 7. */
void app_pong(void) {
  const int PH = 22, LX = 4, RX = SW - 8, TOP = 12;
  int mode = 0, ls = 0, rs = 0, wait = 0, winner = 0;
  float lp = 53, rp = 53, bx = SW / 2, by = SH / 2, vx = 0, vy = 0, dirs = 1;
  while (os_frame()) {
    gfx_clear(C_BG);
    if (!mode) {
      ui_header("PONG");
      gfx_text(20, 34, "A: 1 PLAYER (VS CPU)", C_FG);
      gfx_text(20, 48, "L: 2 PLAYERS", C_FG);
      gfx_text(20, 70, "LEFT: W/S   RIGHT: I/K", C_DIM);
      ui_footer("FIRST TO 7   A+J EXIT");
      if (pressed & BM(B_A)) mode = 1;
      if (pressed & BM(B_L)) mode = 2;
      if (mode) { ls = rs = winner = 0; wait = 40; bx = SW / 2; by = SH / 2; vx = vy = 0; dirs = 1; lp = rp = 53; }
      continue;
    }
    if (winner) { if (pressed & BM(B_L)) mode = 0; }
    else {
      if (held & BM(B_W)) lp -= 3;
      if (held & BM(B_S)) lp += 3;
      if (mode == 2) { if (held & BM(B_I)) rp -= 3; if (held & BM(B_K)) rp += 3; }
      else {
        float c = rp + PH / 2, t = vx > 0 ? by + 2 : SH / 2;
        if (t < c - 4) rp -= 2.0f; else if (t > c + 4) rp += 2.0f;
      }
      if (lp < TOP) lp = TOP;
      if (lp > SH - PH) lp = SH - PH;
      if (rp < TOP) rp = TOP;
      if (rp > SH - PH) rp = SH - PH;

      if (wait > 0) { if (--wait == 0) { vx = 2.0f * dirs; vy = ((rand() % 5) - 2) * 0.5f; } }
      else {
        bx += vx; by += vy;
        if (by < TOP) { by = TOP; vy = fabsf(vy); audio_beep(300, 15); }
        if (by > SH - 4) { by = SH - 4; vy = -fabsf(vy); audio_beep(300, 15); }
        if (vx < 0 && bx <= LX + 4 && bx + 4 >= LX && by + 4 >= lp && by <= lp + PH) {
          bx = LX + 4; vx = fminf(fabsf(vx) * 1.06f, 5.5f);
          vy = ((by + 2) - (lp + PH / 2)) / (PH / 2) * 3.0f; audio_beep(480, 25);
        }
        if (vx > 0 && bx + 4 >= RX && bx <= RX + 4 && by + 4 >= rp && by <= rp + PH) {
          bx = RX - 4; vx = -fminf(fabsf(vx) * 1.06f, 5.5f);
          vy = ((by + 2) - (rp + PH / 2)) / (PH / 2) * 3.0f; audio_beep(480, 25);
        }
        if (bx < -6 || bx > SW + 2) {
          if (bx < 0) { rs++; dirs = -1; } else { ls++; dirs = 1; }
          audio_beep(150, 200);
          bx = SW / 2; by = SH / 2; vx = vy = 0; wait = 40;
          if (ls >= 7) winner = 1;
          if (rs >= 7) winner = 2;
        }
      }
    }
    for (int y = TOP; y < SH; y += 8) gfx_rect(SW / 2 - 1, y, 2, 4, C_PANEL);
    gfx_rect(0, TOP - 1, SW, 1, C_DIM);
    char t[16]; snprintf(t, sizeof t, "%d : %d", ls, rs);
    gfx_text(SW / 2 - (int)strlen(t) * 3, 2, t, C_ACC);
    gfx_rect(LX, (int)lp, 4, PH, C_FG);
    gfx_rect(RX, (int)rp, 4, PH, C_FG);
    if (!winner) gfx_rect((int)bx, (int)by, 4, 4, C_ACC2);
    else {
      gfx_rect(30, 48, 100, 32, C_BG); gfx_box(30, 48, 100, 32, C_ACC);
      snprintf(t, sizeof t, "%s WINS", winner == 1 ? "LEFT" : (mode == 1 ? "CPU" : "RIGHT"));
      gfx_text(80 - (int)strlen(t) * 3, 54, t, C_ACC2);
      gfx_text(46, 68, "L: MENU", C_FG);
    }
  }
}

/* ======================= STOPWATCH / TIMER ======================= */
static void fmt_ms(char *b, size_t n, uint32_t ms) {
  snprintf(b, n, "%02u:%02u.%02u", (unsigned)((ms / 60000) % 100), (unsigned)((ms / 1000) % 60), (unsigned)((ms / 10) % 100));
}
/* L go/stop  J reset  I switch stopwatch<->timer  K lap  timer: W/S +-10 s, A/D +-1 min. Both keep running in the background. */
void app_stopwatch(void) {
  int mode = 0, nl = 0, lapn = 0, alarm_f = 0;
  bool alarm = false, run[2] = {false, false};
  uint32_t tm_set = 300000, laps[5] = {0};
  uint64_t t_us[2] = {0, (uint64_t)tm_set * 1000}, last = time_us_64();
  while (os_frame()) {
    uint64_t now = time_us_64(), dt = now - last; last = now;
    if (run[0]) t_us[0] += dt;
    if (run[1]) { if (t_us[1] > dt) t_us[1] -= dt; else { t_us[1] = 0; run[1] = false; alarm = true; alarm_f = 0; } }
    if (alarm) {
      if ((alarm_f++ % 15) == 0) audio_beep(1000, 120);
      if (pressed) alarm = false;
    } else {
      if (pressed & BM(B_I)) mode ^= 1;
      if (pressed & BM(B_L)) {
        if (mode == 1 && !run[1] && t_us[1] == 0) t_us[1] = (uint64_t)tm_set * 1000;
        run[mode] = !run[mode];
      }
      if (pressed & BM(B_J)) {
        run[mode] = false;
        if (!mode) { t_us[0] = 0; nl = lapn = 0; } else t_us[1] = (uint64_t)tm_set * 1000;
      }
      if (mode == 0 && (pressed & BM(B_K)) && run[0]) {
        uint32_t ms = (uint32_t)(t_us[0] / 1000);
        if (nl < 5) laps[nl++] = ms; else { memmove(laps, laps + 1, 4 * sizeof laps[0]); laps[4] = ms; }
        lapn++;
      }
      if (mode == 1 && !run[1]) {
        int32_t s = (int32_t)tm_set;
        if (pressed & BM(B_W)) s += 10000;
        if (pressed & BM(B_S)) s -= 10000;
        if (pressed & BM(B_D)) s += 60000;
        if (pressed & BM(B_A)) s -= 60000;
        if (s < 10000) s = 10000;
        if (s > 99 * 60000) s = 99 * 60000;
        if ((uint32_t)s != tm_set) { tm_set = (uint32_t)s; t_us[1] = (uint64_t)tm_set * 1000; }
      }
    }

    gfx_clear(C_BG);
    ui_header(mode ? "TIMER" : "STOPWATCH");
    char b[24]; fmt_ms(b, sizeof b, (uint32_t)(t_us[mode] / 1000));
    uint16_t col = alarm ? (((alarm_f / 8) & 1) ? C_BAD : C_FG) : (run[mode] ? C_GOOD : C_FG);
    gfx_text_s(8, 24, b, col, 3);
    gfx_text(8, 50, alarm ? "TIME UP!" : (run[mode] ? "RUNNING" : "STOPPED"), alarm ? C_BAD : C_DIM);
    if (run[mode ^ 1]) gfx_text(SW - 8 - 6 * 8, 50, "BG RUN", C_ACC2);
    if (mode == 0) {
      for (int i = 0; i < nl; i++) {
        char l[12]; fmt_ms(l, sizeof l, laps[i]);
        snprintf(b, sizeof b, "LAP %d  %s", lapn - nl + i + 1, l);
        gfx_text(8, 64 + i * 10, b, C_FG);
      }
    } else {
      fmt_ms(b, sizeof b, tm_set); char s[32]; snprintf(s, sizeof s, "SET %s", b);
      gfx_text(8, 66, s, C_FG);
      gfx_text(8, 82, "W/S +-10 SEC", C_DIM);
      gfx_text(8, 92, "A/D +-1 MIN", C_DIM);
    }
    ui_footer(mode ? "L GO J RESET I STOPWATCH" : "L GO K LAP J RST I TIMER");
  }
}

/* ======================= PIANO ======================= */
/* Monophonic, newest key wins. Global volume/exit chords are off here (they'd fire on chords of notes):
 * hold A+J for ~0.7 s to leave. */
void app_piano(void) {
  static const uint8_t bmap[8] = {B_A, B_S, B_D, B_W, B_J, B_K, B_L, B_I};
  static const char *const note[8] = {"C", "D", "E", "F", "G", "A", "B", "C"};
  static const char *const btn[8] = {"A", "S", "D", "W", "J", "K", "L", "I"};
  static const int freq[8] = {262, 294, 330, 349, 392, 440, 494, 523};
  int cur = -1, hold = 0;
  os_chords(false);
  while (os_frame()) {
    if (cur >= 0 && !(held & BM(bmap[cur]))) cur = -1;
    for (int i = 0; i < 8; i++) if (pressed & BM(bmap[i])) cur = i;
    if (cur < 0) for (int i = 7; i >= 0; i--) if (held & BM(bmap[i])) { cur = i; break; }
    if (cur >= 0) audio_tone(freq[cur]);
    hold = ((held & (BM(B_A) | BM(B_J))) == (BM(B_A) | BM(B_J))) ? hold + 1 : 0;
    if (hold >= 20) break;

    gfx_clear(C_BG);
    ui_header("PIANO");
    for (int i = 0; i < 8; i++) {
      int x = 2 + i * 19; bool on = (held & BM(bmap[i])) != 0;
      gfx_rect(x, 20, 17, 70, on ? C_ACC : C_FG);
      gfx_text(x + 6, 74, note[i], C_BG);
      gfx_text(x + 6, 96, btn[i], on ? C_ACC2 : C_DIM);
    }
    ui_footer("HOLD A+J TO EXIT");
  }
  os_chords(true);
  held = 0; pressed = 0; /* the A+J hold shouldn't leak into the launcher as a chord */
}

/* ======================= COLOR PICKER / FLASHLIGHT ======================= */
void app_color(void) {
  int ch[3] = {255, 150, 20}, sel = 0, rep = 0;
  bool full = false;
  while (os_frame()) {
    if (pressed & BM(B_L)) full = !full;
    if (pressed & BM(B_I)) ch[0] = ch[1] = ch[2] = 255;
    if (!full) {
      if ((pressed & BM(B_A)) && sel > 0) sel--;
      if ((pressed & BM(B_D)) && sel < 2) sel++;
    }
    int dv = (held & BM(B_W)) ? 1 : ((held & BM(B_S)) ? -1 : 0);
    if (dv) {
      rep++;
      int amt = rep == 1 ? 1 : (rep > 24 ? 8 : (rep > 8 ? 3 : 0));
      for (int k = 0; amt && k < 3; k++) if (full || k == sel) {
        ch[k] += dv * amt;
        if (ch[k] < 0) ch[k] = 0;
        if (ch[k] > 255) ch[k] = 255;
      }
    } else rep = 0;

    uint16_t c = RGB(ch[0], ch[1], ch[2]);
    if (full) { gfx_clear(c); continue; } /* flashlight: W/S dims all channels, L returns */
    gfx_clear(C_BG);
    ui_header("COLOR PICKER");
    gfx_rect(4, 18, SW - 8, 40, c);
    gfx_box(4, 18, SW - 8, 40, C_DIM);
    static const uint16_t bar[3] = {RGB(255, 60, 60), RGB(60, 255, 60), RGB(80, 120, 255)};
    static const char *const nm[3] = {"R", "G", "B"};
    for (int k = 0; k < 3; k++) {
      int y = 64 + k * 12; char v[8];
      gfx_text(2, y, k == sel ? ">" : " ", C_ACC2);
      gfx_text(10, y, nm[k], C_FG);
      gfx_rect(22, y, 100, 8, C_PANEL);
      gfx_rect(22, y, ch[k] * 100 / 255, 8, bar[k]);
      snprintf(v, sizeof v, "%3d", ch[k]); gfx_text(128, y, v, C_FG);
    }
    char t[24]; snprintf(t, sizeof t, "RGB565 0X%04X", c); gfx_text(4, 102, t, C_DIM);
    ui_footer("A/D CH W/S VAL L FULL");
  }
}