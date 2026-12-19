#!/usr/bin/env python3
"""Draws a different full-colour 32x32 launcher icon set for every theme and writes src/ui_iconsets.h.
(AQUA is the FULL COLOR theme's Mac OS X Tiger set, WIN7 the Windows 7 theme's Aero set.)

Every set is its own art style, not a recolour: different tile shape, shading, outline and glyph treatment.
  TIGER     black sticker tiles, orange gradient glyphs, tiger-stripe band     OCEAN    glass bubbles
  OLD MAC   1-bit outline + dither + hard shadow, no tile                      TERMINAL green wireframe + glow, corner brackets
  AMBER     solid CRT glyphs with scanlines in a bezel                         GAME BOY 4 shades of pea green, pixel art
  SYNTHWAVE neon outlines over a striped sunset                                IOS      squircle, brand colours, white glyph
  AQUA     candy-gel objects with curved gloss, no tile      WIN7     Aero glass objects, bright rim, diagonal sheen
  IOS DARK  graphite squircle, glowing coloured glyph                          XBOX     green orb with chrome ring, embossed glyph
  STEAM     chamfered slate tile, steel glyph                                  DISCORD  blurple disc, white glyph, online dot
  SPOTIFY   flat green disc, black glyph                                       WIN 98   bevelled grey tile, 16-colour pixel art

Sets with few colours are stored 4 bits per pixel, the rest 8 bits with a 63-colour palette (index 0 = clear).
Needs Pillow + numpy (build time only).    usage: python3 tools/make_iconsets.py [--preview out.png]"""
import os, sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageChops

K = 6
N = 32 * K
ORDER = ['MEDIA', 'JS', 'SNAKE', 'BREAKOUT', 'CALC', 'INFO', 'TETRIS', 'PONG', 'STOPWATCH', 'PIANO', 'COLOR', 'FILES', 'SETTINGS', 'GB']
TINT = {'MEDIA': (255, 40, 40), 'JS': (236, 55, 80), 'SNAKE': (110, 180, 40), 'BREAKOUT': (240, 110, 30),
        'CALC': (255, 149, 0), 'INFO': (10, 132, 255), 'TETRIS': (0, 170, 230), 'PONG': (90, 92, 110), 'STOPWATCH': (255, 69, 58),
        'PIANO': (255, 45, 110), 'COLOR': (175, 82, 222), 'FILES': (30, 144, 255), 'SETTINGS': (142, 142, 147), 'GB': (130, 160, 30)}

# ------------------------------------------------------------------ glyphs (32x32 coords, roles: main / acc / det / cut)
class G:
    def __init__(self, s=1.0, ox=0.0, oy=0.0):
        self.s, self.ox, self.oy = s, ox, oy
        self.m = {r: Image.new('L', (N, N), 0) for r in ('main', 'acc', 'det', 'cut')}
    def t(self, x, y): return ((16 + (x - 16) * self.s + self.ox) * K, (16 + (y - 16) * self.s + self.oy) * K)
    def d(self, role): return ImageDraw.Draw(self.m[role])
    def rr(self, role, b, r):
        (x0, y0), (x1, y1) = self.t(b[0], b[1]), self.t(b[2], b[3]); self.d(role).rounded_rectangle([x0, y0, x1, y1], max(0, r * self.s * K), fill=255)
    def ell(self, role, b):
        (x0, y0), (x1, y1) = self.t(b[0], b[1]), self.t(b[2], b[3]); self.d(role).ellipse([x0, y0, x1, y1], fill=255)
    def poly(self, role, pts): self.d(role).polygon([self.t(x, y) for x, y in pts], fill=255)
    def line(self, role, pts, w, round_=True):
        p = [self.t(x, y) for x, y in pts]; ww = max(1, int(w * self.s * K)); d = self.d(role)
        d.line(p, fill=255, width=ww, joint='curve')
        if round_:
            for x, y in p: d.ellipse([x - ww / 2, y - ww / 2, x + ww / 2, y + ww / 2], fill=255)
    def hole(self, role, b):
        (x0, y0), (x1, y1) = self.t(b[0], b[1]), self.t(b[2], b[3]); self.d(role).ellipse([x0, y0, x1, y1], fill=0)
    def pie(self, role, b, a0, a1):
        (x0, y0), (x1, y1) = self.t(b[0], b[1]), self.t(b[2], b[3]); self.d(role).pieslice([x0, y0, x1, y1], a0, a1, fill=255)
    def arc(self, role, c, r, a0, a1, w):
        pts = [(c[0] + r * math.cos(math.radians(a)), c[1] - r * math.sin(math.radians(a))) for a in range(a0, a1 + 1, 6)]; self.line(role, pts, w)
    def done(self):
        main = ImageChops.subtract(self.m['main'], self.m['cut'])
        out = {'main': main, 'acc': self.m['acc'], 'det': self.m['det']}
        out['all'] = ImageChops.lighter(ImageChops.lighter(main, out['acc']), out['det'])
        return out

def g_media(g):
    g.rr('main', (3, 5, 29, 22.5), 3); g.rr('main', (10, 24.5, 22, 27.5), 1.2); g.rr('main', (14, 22, 18, 25), 0.5)
    g.poly('acc', [(12.5, 9), (12.5, 18.8), (21, 13.9)])
def g_js(g):
    g.rr('main', (2, 9, 30, 24), 7); g.ell('main', (2.5, 14, 11, 28)); g.ell('main', (21, 14, 29.5, 28))
    g.line('det', [(8.5, 12.5), (8.5, 21)], 3.2, False); g.line('det', [(4.2, 16.7), (12.8, 16.7)], 3.2, False)
    g.ell('acc', (18.8, 16, 24.6, 21.8)); g.ell('acc', (23.4, 12, 29.2, 17.8))
def g_snake(g):
    path = [(24, 6.5), (9, 6.5), (9, 16), (23, 16), (23, 25.5), (11, 25.5)]
    g.line('main', path, 5.6); g.ell('main', (5.5, 21.5, 14, 29.5))
    g.poly('acc', [(6, 25.5), (1.4, 23.6), (1.4, 27.4)]); g.ell('det', (9, 23, 12.4, 26.4))
def g_breakout(g):
    for r in range(3):
        for c in range(4): g.rr('main', (3.6 + c * 6.3, 4.4 + r * 4.2, 3.6 + c * 6.3 + 5.4, 4.4 + r * 4.2 + 3.2), 0.8)
    g.ell('acc', (14, 17.4, 18.4, 21.8)); g.rr('det', (8.5, 25.5, 23.5, 28.5), 1.5)
def g_calc(g):
    g.rr('main', (5.5, 2.5, 26.5, 29.5), 3.4); g.rr('det', (8.6, 5.4, 23.4, 11.4), 1.2)
    for r in range(4):
        for c in range(4): g.rr('acc' if c == 3 else 'det', (8.6 + c * 4.0, 13.8 + r * 3.9, 8.6 + c * 4.0 + 3.1, 13.8 + r * 3.9 + 2.9), 0.7)
def g_info(g):
    for i in range(4):
        x = 10.6 + i * 3.8
        for a, b in ((2.5, 7.5), (24.5, 29.5)): g.rr('det', (x, a, x + 1.9, b), 0.5); g.rr('det', (a, x, b, x + 1.9), 0.5)
    g.rr('main', (6.5, 6.5, 25.5, 25.5), 2.8); g.rr('acc', (11, 11, 21, 21), 1.4)
def g_tetris(g):
    grid = ['.P...', 'PPP.C', '..O.C', 'OOO.C', 'GGGGC']; u = 4.9
    for r, row in enumerate(grid):
        for c, ch in enumerate(row):
            if ch == '.': continue
            x, y = 3.7 + c * (u + 0.35), 3.7 + r * (u + 0.35)
            g.rr({'C': 'acc', 'O': 'det'}.get(ch, 'main'), (x, y, x + u, y + u), 0.8)
def g_pong(g):
    for y in range(4, 29, 4): g.rr('det', (15.1, y, 16.9, y + 2.4), 0.3)
    g.rr('main', (4.5, 8.5, 8.3, 21.5), 1.2); g.rr('main', (23.7, 10.5, 27.5, 23.5), 1.2); g.ell('acc', (14.6, 14.2, 19.4, 19))
def g_stopwatch(g):
    g.rr('det', (13.4, 2, 18.6, 6.4), 1.2); g.poly('det', [(24.6, 6.4), (27.4, 4.6), (28.8, 6.9), (26, 8.6)])
    g.ell('main', (3, 5, 29, 31)); g.ell('cut', (6, 8, 26, 28))
    g.line('acc', [(16, 18), (16 + 6 * math.sin(math.radians(40)), 18 - 6 * math.cos(math.radians(40)))], 1.8)
    g.ell('acc', (14.4, 16.4, 17.6, 19.6))
def g_piano(g):
    g.rr('main', (2, 6, 30, 27), 3); kw = 24.0 / 7
    for i in range(7): g.rr('acc', (4 + i * kw + 0.25, 8.5, 4 + (i + 1) * kw - 0.25, 24.5), 0.4)
    for i in (0, 1, 3, 4, 5): g.rr('det', (4 + (i + 1) * kw - 1.3, 8.5, 4 + (i + 1) * kw + 1.3, 18), 0.5)
def g_color(g):
    g.ell('main', (2.5, 5.5, 29.5, 28)); g.ell('main', (5, 4.5, 18, 12)); g.ell('cut', (20, 17, 26.2, 23))
    for cx, cy in ((8.5, 12.5), (14.6, 9.6), (21.4, 11.6), (8.5, 20.5)): g.ell('acc', (cx - 2.7, cy - 2.6, cx + 2.7, cy + 2.6))
def g_files(g):
    g.rr('main', (2.5, 5.5, 14, 12), 1.8); g.rr('main', (2.5, 8.5, 29.5, 27.5), 2.6)
    g.rr('acc', (5, 7.5, 26, 14), 0.8); g.rr('det', (2.5, 13, 29.5, 28), 2.6)
def g_settings(g):
    cx = cy = 16
    for i in range(8):
        a = i * math.pi / 4
        g.poly('main', [(cx + math.cos(a + da) * r, cy + math.sin(a + da) * r) for r, da in ((9, -0.2), (13.8, -0.14), (13.8, 0.14), (9, 0.2))])
    g.ell('main', (cx - 11, cy - 11, cx + 11, cy + 11)); g.ell('cut', (cx - 4.8, cy - 4.8, cx + 4.8, cy + 4.8)); g.ell('acc', (cx - 3, cy - 3, cx + 3, cy + 3))
def g_gb(g):
    g.rr('main', (6.5, 2, 25.5, 30), 2.4); g.poly('main', [(25.5, 24), (25.5, 29), (22, 30), (25.5, 24)])
    g.rr('det', (9.5, 5, 22.5, 15.4), 1.2); g.line('acc', [(11.8, 21.2), (11.8, 25.8)], 2.2, False); g.line('acc', [(9.5, 23.5), (14.1, 23.5)], 2.2, False)
    g.ell('acc', (17.2, 22.2, 20.4, 25.4)); g.ell('acc', (20.4, 20, 23.6, 23.2))
GLYPH = dict(MEDIA=g_media, JS=g_js, SNAKE=g_snake, BREAKOUT=g_breakout, CALC=g_calc, INFO=g_info, TETRIS=g_tetris,
             PONG=g_pong, STOPWATCH=g_stopwatch, PIANO=g_piano, COLOR=g_color, FILES=g_files, SETTINGS=g_settings, GB=g_gb)


# ---- extra objects: each theme picks the one that looks like that world's app (see MAPS below)
def gear(g, role, cx, cy, ro, ri, teeth=8):
    for i in range(teeth):
        a = i * 2 * math.pi / teeth; w = 0.55 * math.pi / teeth
        g.poly(role, [(cx + math.cos(a + da) * r, cy + math.sin(a + da) * r) for r, da in ((ri - 1, -w * 1.4), (ro, -w * 0.8), (ro, w * 0.8), (ri - 1, w * 1.4))])
    g.ell(role, (cx - ri, cy - ri, cx + ri, cy + ri))
def o_orb(g):    # Windows Media Player: glossy orb, glass ring, play arrow
    g.ell('main', (2.5, 2.5, 29.5, 29.5)); g.ell('det', (4.2, 4.2, 27.8, 27.8)); g.hole('det', (6.4, 6.4, 25.6, 25.6)); g.poly('acc', [(12.2, 9.4), (12.2, 22.6), (23.6, 16)])
def o_qt(g):     # QuickTime-style Q
    g.ell('main', (2.5, 2.5, 29.5, 29.5)); g.hole('main', (8, 8, 24, 24)); g.line('det', [(19, 19), (27, 27.5)], 4.6); g.poly('acc', [(13, 11), (13, 21), (21.5, 16)])
def o_tv(g):
    g.rr('main', (3, 8.5, 29, 27.5), 3); g.rr('det', (5.6, 11, 21.4, 25), 2); g.line('acc', [(11, 8.5), (7, 3)], 1.4); g.line('acc', [(21, 8.5), (25.5, 3)], 1.4)
    g.ell('acc', (23.4, 12.6, 26.6, 15.8)); g.ell('acc', (23.4, 18.4, 26.6, 21.6))
def o_cassette(g):
    g.rr('main', (2.5, 6, 29.5, 26.5), 2.5); g.rr('det', (6, 8.4, 26, 15), 1); g.rr('cut', (8, 17, 24, 23.5), 3); g.ell('acc', (10, 18, 14, 22)); g.ell('acc', (18, 18, 22, 22))
def o_disc(g):
    g.ell('main', (2.5, 2.5, 29.5, 29.5)); g.hole('main', (12.8, 12.8, 19.2, 19.2)); g.ell('det', (6.5, 6.5, 25.5, 25.5)); g.hole('det', (8.4, 8.4, 23.6, 23.6)); g.poly('acc', [(16, 16), (27, 9.5), (29, 14.5)])
def o_speaker(g):
    g.rr('main', (3, 11, 10.5, 21), 1.2); g.poly('main', [(9.5, 11), (17, 4.5), (17, 27.5), (9.5, 21)]); g.arc('acc', (17, 16), 6.5, -50, 50, 2.4); g.arc('acc', (17, 16), 11.5, -50, 50, 2.4)
def o_arcs(g):
    for r, w in ((13.5, 3.4), (9.4, 3.0), (5.4, 2.6)): g.arc('main', (16, 23.5), r, 36, 144, w)
def o_finder(g):
    g.rr('main', (3, 3, 29, 29), 6); g.rr('det', (16.5, 3, 29, 29), 6); g.rr('det', (16.5, 3, 22, 29), 0)
    g.rr('acc', (9.2, 8.5, 11.6, 14.5), 1); g.rr('acc', (21, 8.5, 23.4, 14.5), 1); g.line('acc', [(7.5, 21.5), (11, 24.5), (21.5, 24.5), (25, 21.5)], 1.7); g.line('acc', [(16.5, 10), (15, 17.5), (17.8, 17.5)], 1.2)
def o_floppy(g):
    g.poly('main', [(3, 3), (25.5, 3), (29, 6.5), (29, 29), (3, 29)]); g.rr('det', (9, 3, 23, 11.5), 0.8); g.rr('cut', (17.5, 4.8, 20.5, 9.6), 0.4); g.rr('acc', (7, 16, 25, 29), 1)
def o_hdd(g):
    g.rr('main', (2.5, 9, 29.5, 25.5), 3); g.rr('det', (5, 12, 19, 14), 0.5); g.rr('det', (5, 16, 19, 18), 0.5); g.rr('det', (5, 20, 19, 22), 0.5); g.ell('acc', (23.2, 13, 26.2, 16)); g.ell('acc', (23.2, 19, 26.2, 22))
def o_books(g):
    g.rr('main', (4, 5, 10.5, 27.5), 1.2); g.rr('main', (12.5, 5, 19, 27.5), 1.2); g.poly('det', [(21, 7.5), (27, 5.5), (30.5, 24.5), (24.5, 26.5)])
    g.rr('acc', (4, 9, 10.5, 11), 0.2); g.rr('acc', (12.5, 9, 19, 11), 0.2)
def o_tree(g):
    g.rr('acc', (2, 3, 13, 9.5), 0.8); g.line('main', [(5.5, 9.5), (5.5, 25.5)], 2, False)
    for y in (14.5, 20.5, 26): g.line('main', [(5.5, y), (13, y)], 2, False)
    for y, x1 in ((12, 29), (18, 25), (23.5, 29)): g.rr('det', (14, y, x1, y + 5), 0.8)
def o_switch(g):    # Tiger System Preferences light switch
    g.rr('main', (8.5, 3, 23.5, 29), 4); g.rr('det', (11, 5.6, 21, 15.5), 2); g.rr('acc', (11, 17.5, 21, 26.5), 2)
def o_sliders(g):
    for x, ky in ((6.5, 9), (16, 19), (25.5, 13)): g.rr('main', (x - 1.4, 3.5, x + 1.4, 28.5), 1.2); g.rr('det', (x - 4.4, ky - 2.6, x + 4.4, ky + 2.6), 1.6)
def o_gears2(g):
    gear(g, 'main', 12.5, 18.5, 11.5, 8.6, 8); g.hole('main', (9, 15, 16, 22)); gear(g, 'det', 24, 8, 7, 5, 6); g.hole('det', (21.8, 5.8, 26.2, 10.2))
def o_i(g):
    g.ell('main', (2.5, 2.5, 29.5, 29.5)); g.ell('acc', (13.8, 7, 18.2, 11.4)); g.rr('acc', (13.8, 13.4, 18.2, 25), 1)
def o_monitor(g):
    g.rr('main', (2.5, 3.5, 29.5, 22.5), 2.6); g.rr('det', (5, 6, 27, 20), 1); g.rr('acc', (13, 23, 19, 26.5), 0.4); g.rr('acc', (8, 26.5, 24, 29.5), 1.5)
def o_macplus(g):
    g.rr('main', (6, 2.5, 26, 27), 2.6); g.rr('det', (9.2, 6, 22.8, 16.8), 2.2); g.rr('acc', (10, 20.6, 22, 22.6), 0.4); g.rr('acc', (4.5, 27, 27.5, 30), 1.2)
def o_clock(g):
    g.ell('main', (2.8, 2.8, 29.2, 29.2)); g.ell('det', (5.6, 5.6, 26.4, 26.4)); g.line('acc', [(16, 16), (16, 8.6)], 2, False); g.line('acc', [(16, 16), (21.6, 19)], 2, False); g.ell('acc', (14.4, 14.4, 17.6, 17.6))
    for a in range(0, 360, 90): g.line('acc', [(16 + 9.4 * math.sin(math.radians(a)), 16 - 9.4 * math.cos(math.radians(a))), (16 + 10.6 * math.sin(math.radians(a)), 16 - 10.6 * math.cos(math.radians(a)))], 1.2, False)
SEG = {0: 'abcdef', 1: 'bc', 2: 'abged', 3: 'abgcd', 4: 'fgbc', 5: 'afgcd', 6: 'afgedc', 7: 'abc', 8: 'abcdefg', 9: 'abcdfg'}
def o_digits(g):
    g.rr('main', (1.5, 7.5, 30.5, 25.5), 2.4)
    for dg, x in ((1, 4), (2, 10.6), (3, 18.6), (0, 25)):
        w, h = 3.4, 5.2; y = 9.9
        segs = {'a': (x, y, x + w, y + 1.1), 'g': (x, y + h - 0.2, x + w, y + h + 0.9), 'd': (x, y + 2 * h - 1.3, x + w, y + 2 * h - 0.2),
                'f': (x, y, x + 1.1, y + h), 'b': (x + w - 1.1, y, x + w, y + h), 'e': (x, y + h, x + 1.1, y + 2 * h - 0.4), 'c': (x + w - 1.1, y + h, x + w, y + 2 * h - 0.4)}
        for c in SEG[dg]: g.rr('acc', segs[c], 0.2)
    g.rr('det', (16.0, 12.2, 17.4, 13.6), 0.2); g.rr('det', (16.0, 17.6, 17.4, 19), 0.2)
def o_hourglass(g):
    g.rr('main', (5.5, 2.5, 26.5, 5.5), 1.2); g.rr('main', (5.5, 26.5, 26.5, 29.5), 1.2); g.poly('det', [(8, 6), (24, 6), (17.2, 16), (24, 26), (8, 26), (14.8, 16)])
    g.poly('acc', [(10.5, 7.4), (21.5, 7.4), (16, 12.8)]); g.poly('acc', [(10.5, 25.4), (21.5, 25.4), (16, 19.6)])
def o_wheel(g):
    for i in range(6): g.pie(('main', 'det', 'acc')[i % 3], (2.5, 2.5, 29.5, 29.5), i * 60, (i + 1) * 60)
    for r in ('main', 'det', 'acc'): g.hole(r, (11.4, 11.4, 20.6, 20.6))
def o_bars(g):
    g.rr('main', (3.5, 7, 10.5, 27), 1.4); g.rr('det', (12.5, 12, 19.5, 27), 1.4); g.rr('acc', (21.5, 3.5, 28.5, 27), 1.4)
def o_joystick(g):
    g.rr('main', (4.5, 21.5, 27.5, 28.5), 2.6); g.line('det', [(16, 22), (16, 11)], 3.2, False); g.ell('acc', (10.2, 2.5, 21.8, 14)); g.ell('acc', (6.5, 23.6, 9.7, 26.8)); g.ell('acc', (22.3, 23.6, 25.5, 26.8))
def o_folder(g):    # open-style desktop folder
    g.rr('main', (2.5, 5.5, 14, 12), 1.8); g.rr('main', (2.5, 8.5, 29.5, 27.5), 2.2); g.rr('det', (2.5, 13, 29.5, 27.5), 2.2); g.rr('acc', (5, 10.4, 26, 14), 0.6)
def o_chip(g):
    for i in range(4):
        x = 10.6 + i * 3.8
        for a, b in ((2.5, 7.5), (24.5, 29.5)): g.rr('det', (x, a, x + 1.9, b), 0.5); g.rr('det', (a, x, b, x + 1.9), 0.5)
    g.rr('main', (6.5, 6.5, 25.5, 25.5), 2.8); g.rr('acc', (11, 11, 21, 21), 1.4)
INV = ['..#.....#..', '...#...#...', '..#######..', '.##.###.##.', '###########', '#.#######.#', '#.#.....#.#', '...##.##...']
def o_invader(g):
    c = 2.4; ox = (32 - 11 * c) / 2; oy = (32 - 8 * c) / 2
    for r, row in enumerate(INV):
        for k, ch in enumerate(row):
            if ch == '#': g.rr('main', (ox + k * c, oy + r * c, ox + (k + 1) * c + 0.15, oy + (r + 1) * c + 0.15), 0.2)
GLYPH.update(orb=o_orb, qt=o_qt, tv=o_tv, cassette=o_cassette, disc=o_disc, speaker=o_speaker, arcs=o_arcs, finder=o_finder, floppy=o_floppy, hdd=o_hdd,
             books=o_books, tree=o_tree, switch=o_switch, sliders=o_sliders, gears2=o_gears2, i=o_i, monitor=o_monitor, macplus=o_macplus, clock=o_clock,
             digits=o_digits, hourglass=o_hourglass, wheel=o_wheel, bars=o_bars, joystick=o_joystick, invader=o_invader, folder=o_folder, chip=o_chip)

# which object each theme draws for each app ("what that world's app actually looks like"); anything not listed keeps the default glyph
MAPS = {
 'AQUA':   dict(MEDIA='qt', FILES='finder', SETTINGS='switch', STOPWATCH='clock', COLOR='wheel', INFO='chip'),
 'WIN7':   dict(MEDIA='orb', FILES='folder', SETTINGS='gears2', STOPWATCH='clock', INFO='monitor', COLOR='wheel'),
 'WIN98':  dict(MEDIA='disc', FILES='folder', SETTINGS='sliders', STOPWATCH='hourglass', INFO='monitor', JS='joystick'),
 'OLDMAC': dict(MEDIA='tv', FILES='floppy', SETTINGS='sliders', STOPWATCH='clock', INFO='macplus', COLOR='wheel'),
 'TERMINAL': dict(MEDIA='cassette', FILES='tree', SETTINGS='sliders', STOPWATCH='digits', INFO='chip', JS='invader'),
 'AMBER':  dict(MEDIA='tv', FILES='floppy', SETTINGS='switch', STOPWATCH='digits', INFO='monitor', JS='invader'),
 'GAMEBOY': dict(MEDIA='cassette', FILES='books', SETTINGS='gears2', STOPWATCH='hourglass', JS='joystick'),
 'SYNTH':  dict(MEDIA='cassette', FILES='floppy', SETTINGS='sliders', STOPWATCH='clock', INFO='monitor', JS='invader'),
 'IOS':    dict(MEDIA='tv', FILES='folder', STOPWATCH='clock', INFO='i', COLOR='wheel'),
 'IOSDARK': dict(MEDIA='tv', FILES='folder', STOPWATCH='clock', INFO='i', COLOR='wheel'),
 'XBOX':   dict(MEDIA='disc', FILES='hdd', SETTINGS='gears2', INFO='monitor', STOPWATCH='hourglass'),
 'STEAM':  dict(MEDIA='tv', FILES='books', SETTINGS='gears2', INFO='monitor', COLOR='wheel'),
 'DISCORD': dict(MEDIA='speaker', FILES='tree', INFO='i', PIANO='speaker'),
 'SPOTIFY': dict(MEDIA='arcs', FILES='books', SETTINGS='sliders', INFO='i'),
}
CUR_MAP = {}
def glyph(name, s=1.0, ox=0.0, oy=0.0):
    g = G(s, ox, oy); GLYPH[CUR_MAP.get(name, name)](g); return g.done()
def objname(n): return CUR_MAP.get(n, n)

# ------------------------------------------------------------------ paint helpers (all at N x N, RGBA)
def blank(): return Image.new('RGBA', (N, N), (0, 0, 0, 0))
def A(m): return np.asarray(m, float) / 255
def put(im, m, color, alpha=1.0):
    l = Image.new('RGBA', (N, N), tuple(int(v) for v in color) + (255,))
    l.putalpha(Image.fromarray((A(m) * alpha * 255).astype(np.uint8))); im.alpha_composite(l)
def grad(im, m, c1, c2, y0, y1, alpha=1.0):
    t = np.clip((np.arange(N) / K - y0) / max(1e-6, y1 - y0), 0, 1)[:, None, None]
    g = np.array(c1, float) + (np.array(c2, float) - np.array(c1, float)) * t
    g = np.repeat(g, N, axis=1)
    l = Image.fromarray(np.dstack([g, np.full((N, N, 1), 255.0)]).astype(np.uint8), 'RGBA')
    l.putalpha(Image.fromarray((A(m) * alpha * 255).astype(np.uint8))); im.alpha_composite(l)
def radial(im, m, c1, c2, cx, cy, r):
    yy, xx = np.mgrid[0:N, 0:N] / K
    t = np.clip(np.hypot(xx - cx, yy - cy) / r, 0, 1)[:, :, None]
    g = np.array(c1, float) + (np.array(c2, float) - np.array(c1, float)) * t
    l = Image.fromarray(np.dstack([g, np.full((N, N, 1), 255.0)]).astype(np.uint8), 'RGBA')
    l.putalpha(m); im.alpha_composite(l)
def shape(fn):
    m = Image.new('L', (N, N), 0); fn(ImageDraw.Draw(m)); return m
def Rr(b, r): return shape(lambda d: d.rounded_rectangle([b[0] * K, b[1] * K, b[2] * K, b[3] * K], r * K, fill=255))
def El(b): return shape(lambda d: d.ellipse([b[0] * K, b[1] * K, b[2] * K, b[3] * K], fill=255))
def Po(pts): return shape(lambda d: d.polygon([(x * K, y * K) for x, y in pts], fill=255))
def squircle(b, n=4.5):
    cx, cy, a, bb = (b[0] + b[2]) / 2, (b[1] + b[3]) / 2, (b[2] - b[0]) / 2, (b[3] - b[1]) / 2
    pts = []
    for i in range(160):
        t = i / 160 * 2 * math.pi; c, s = math.cos(t), math.sin(t)
        pts.append((cx + a * abs(c) ** (2 / n) * (1 if c >= 0 else -1), cy + bb * abs(s) ** (2 / n) * (1 if s >= 0 else -1)))
    return Po(pts)
def grow(m, px): return m.filter(ImageFilter.MaxFilter(int(px * K) * 2 + 1)) if px > 0 else m
def shrink(m, px): return m.filter(ImageFilter.MinFilter(int(px * K) * 2 + 1)) if px > 0 else m
def edge(m, w=0.9): return ImageChops.subtract(m, shrink(m, w))
def blur(m, r): return m.filter(ImageFilter.GaussianBlur(r * K))
def shift(m, dx, dy): return ImageChops.offset(m, int(dx * K), int(dy * K))
def mul(a, b): return Image.fromarray((A(a) * A(b) * 255).astype(np.uint8))
def sub(a, b): return ImageChops.subtract(a, b)
def add(a, b): return ImageChops.lighter(a, b)
def mix(c1, c2, t): return tuple(int(c1[i] + (c2[i] - c1[i]) * t) for i in range(3))
def lighten(c, t): return mix(c, (255, 255, 255), t)
def darken(c, t): return mix(c, (0, 0, 0), t)
def rect(x0, y0, x1, y1): return shape(lambda d: d.rectangle([min(x0, x1) * K, min(y0, y1) * K, max(x0, x1) * K, max(y0, y1) * K], fill=255))
def band(y0, y1): return shape(lambda d: d.rectangle([0, y0 * K, N, y1 * K], fill=255))
def gloss(im, tile, ya, yb, a=0.45):
    w = El((-6, ya - (yb - ya) * 1.0, 38, ya + (yb - ya) * 0.9)); m = mul(w, tile)
    t = np.clip(1 - (np.arange(N) / K - ya) / max(1e-6, (yb - ya)), 0, 1)[:, None]
    put(im, Image.fromarray((A(m) * t * 255).astype(np.uint8)), (255, 255, 255), a)

def two_tone(im, g, main, det_on, acc_on, det_off, acc_off):
    """main colour, with det/acc shown in other colours where they sit on the main shape and in their own colours where they stand alone"""
    put(im, g['main'], main)
    put(im, mul(g['det'], g['main']), det_on); put(im, sub(g['det'], g['main']), det_off)
    put(im, mul(g['acc'], g['main']), acc_on); put(im, sub(g['acc'], g['main']), acc_off)

# ------------------------------------------------------------------ the 14 styles. Each returns an RGBA supersampled image.
def s_tiger(n):
    im = blank(); tile = Rr((2, 2, 30, 30), 5); g = glyph(n, 0.70)
    put(im, grow(tile, 0.5), (0, 0, 0)); grad(im, tile, (60, 34, 12), (14, 8, 3), 2, 30)
    for k in range(-2, 5):   # tiger stripes: diagonal band across the lower part of the tile
        st = Po([(-4 + k * 10, 34), (2 + k * 10, 34), (14 + k * 10, 14), (8 + k * 10, 14)]); put(im, mul(st, tile), (214, 118, 24), 0.55)
    put(im, mul(band(2, 3.6), tile), (255, 214, 70), 0.6)
    put(im, grow(g['all'], 0.9), (0, 0, 0)); grad(im, g['main'], (255, 226, 90), (255, 130, 14), 6, 26)
    grad(im, g['det'], (255, 160, 40), (170, 70, 8), 6, 26); put(im, g['acc'], (255, 250, 220)); put(im, edge(g['main'], 0.5), (255, 255, 230), 0.5)
    return im
def s_ocean(n):
    im = blank(); disc = El((2, 2, 30, 30)); g = glyph(n, 0.66, 0, 0.5)
    put(im, grow(disc, 0.5), (8, 40, 100)); radial(im, disc, (60, 190, 255), (10, 60, 150), 13, 12, 18)
    put(im, edge(disc, 1.2), (160, 230, 255), 0.45)
    put(im, shift(g['all'], 0, 0.8), (6, 40, 100), 0.55); put(im, g['main'], (240, 252, 255)); put(im, g['det'], (150, 220, 255)); put(im, g['acc'], (255, 255, 255))
    put(im, mul(El((6, 3.4, 26, 14)), disc), (255, 255, 255), 0.28)
    for bx, by, br in ((24.5, 21, 1.5), (21, 25.5, 0.9), (7, 25, 1.1)): put(im, El((bx - br, by - br, bx + br, by + br)), (210, 245, 255), 0.7)
    return im
def s_oldmac(n):
    im = blank(); g = glyph(n, 1.0)
    u = g['all']; ol = grow(u, 0.75)
    put(im, shift(ol, 1.2, 1.2), (0, 0, 0), 0.5)   # dithered later = hard shadow
    put(im, ol, (0, 0, 0)); put(im, u, (255, 255, 255)); put(im, g['det'], (140, 140, 140)); put(im, g['acc'], (0, 0, 0))
    put(im, edge(g['main'], 0.45), (0, 0, 0))
    return im
def s_terminal(n):
    im = blank(); g = glyph(n, 0.86); u = g['all']
    put(im, blur(grow(edge(u, 0.9), 0.4), 1.1), (0, 200, 60), 0.55)
    put(im, u, (0, 70, 20), 0.55); put(im, g['acc'], (0, 150, 45), 0.8)
    put(im, edge(u, 0.55), (90, 255, 130)); put(im, edge(g['acc'], 0.5), (190, 255, 205)); put(im, edge(g['det'], 0.45), (0, 200, 60))
    for (x, y, sx, sy) in ((1, 1, 1, 1), (31, 1, -1, 1), (1, 31, 1, -1), (31, 31, -1, -1)):
        put(im, rect(x, y, x + 4 * sx, y + 0.8 * sy), (0, 150, 45)); put(im, rect(x, y, x + 0.8 * sx, y + 4 * sy), (0, 150, 45))
    return im
def s_amber(n):
    im = blank(); g = glyph(n, 0.74); u = g['all']; bez = Rr((1.5, 1.5, 30.5, 30.5), 4)
    put(im, bez, (22, 12, 0)); put(im, edge(bez, 0.9), (150, 92, 0))
    put(im, u, (255, 176, 0)); put(im, g['det'], (140, 84, 0)); put(im, g['acc'], (255, 226, 130)); put(im, edge(u, 0.4), (255, 214, 90))
    for y in range(3, 30, 3): put(im, mul(band(y, y + 1), bez), (10, 5, 0), 0.5)
    return im
def s_gameboy(n):
    im = blank(); g = {k: pix(v) for k, v in glyph(n, 0.78, 0, 0).items()}; u = g['all']
    D, M, L, X = (15, 56, 15), (48, 98, 48), (139, 172, 15), (155, 188, 15)
    box = Rr((2, 2, 29, 29), 2); put(im, box, D); put(im, shrink(box, 1.1), X)
    put(im, shift(u, 1, 1), M); put(im, u, D); put(im, g['det'], L); put(im, g['acc'], M)
    return im
def s_synth(n):
    im = blank(); tile = Rr((2, 2, 30, 30), 4); g = glyph(n, 0.70)
    grad(im, tile, (30, 8, 60), (8, 2, 20), 2, 30); sun = mul(El((6, 7, 26, 27)), tile)
    grad(im, sun, (255, 230, 90), (255, 40, 160), 7, 27, 0.9)
    for y, h in ((20, 0.8), (22.5, 1.2), (25, 1.6)): put(im, mul(band(y, y + h), tile), (8, 2, 20))
    put(im, mul(band(27.5, 28), tile), (80, 230, 255), 0.9)
    put(im, blur(edge(g['all'], 1.0), 0.9), (255, 60, 180), 0.8); put(im, g['all'], (18, 6, 36), 0.85)
    put(im, edge(g['all'], 0.7), (255, 80, 200)); put(im, edge(g['acc'], 0.6), (90, 235, 255)); put(im, edge(tile, 0.6), (255, 60, 180), 0.8)
    return im
def s_ios(n):
    im = blank(); tile = squircle((2, 2, 30, 30)); tint = TINT[n]; g = glyph(n, 0.68)
    grad(im, tile, lighten(tint, 0.38), darken(tint, 0.15), 2, 30)
    put(im, shift(g['all'], 0, 0.6), darken(tint, 0.5), 0.45)
    two_tone(im, g, (255, 255, 255), mix(tint, (255, 255, 255), 0.35), darken(tint, 0.22), (255, 255, 255), (255, 255, 255))
    return im
def s_iosdark(n):
    im = blank(); tile = squircle((2, 2, 30, 30)); tint = TINT[n]; g = glyph(n, 0.68)
    grad(im, tile, (58, 58, 66), (22, 22, 28), 2, 30); put(im, edge(tile, 0.8), (110, 110, 124), 0.8)
    put(im, blur(g['all'], 1.2), tint, 0.5)
    grad(im, g['main'], lighten(tint, 0.35), tint, 6, 26); put(im, g['det'], darken(tint, 0.25)); put(im, g['acc'], (255, 255, 255))
    return im
def s_xbox(n):
    im = blank(); disc = El((1.5, 1.5, 30.5, 30.5)); g = glyph(n, 0.66)
    grad(im, disc, (236, 240, 232), (110, 120, 108), 1.5, 30.5); inner = shrink(disc, 1.7)
    radial(im, inner, (190, 240, 70), (24, 70, 8), 13, 11, 19)
    put(im, shift(g['all'], 0.9, 0.9), (200, 255, 120), 0.8); put(im, shift(g['all'], -0.6, -0.6), (0, 0, 0), 0.7)
    put(im, g['main'], (8, 22, 6)); put(im, g['det'], (30, 70, 14)); put(im, g['acc'], (255, 255, 255))
    put(im, mul(El((5, 2.6, 27, 14)), inner), (255, 255, 255), 0.30)
    return im
def s_steam(n):
    im = blank(); g = glyph(n, 0.70)
    pts = [(6, 2), (30, 2), (30, 30), (2, 30), (2, 6)]; tile = Po(pts)
    grad(im, tile, (56, 78, 104), (20, 26, 34), 2, 30); put(im, mul(band(2, 3.2), tile), (102, 192, 244), 0.85)
    put(im, edge(tile, 0.6), (12, 16, 22))
    put(im, shift(g['all'], 0, 0.7), (8, 12, 18), 0.6); put(im, g['main'], (199, 213, 224)); put(im, g['det'], (110, 130, 150)); put(im, g['acc'], (102, 192, 244))
    return im
def s_discord(n):
    im = blank(); disc = El((1.5, 1.5, 30.5, 30.5)); g = glyph(n, 0.62, -0.5, -0.5)
    grad(im, disc, (110, 122, 250), (70, 82, 220), 1.5, 30.5)
    two_tone(im, g, (255, 255, 255), (150, 160, 250), (70, 82, 220), (225, 228, 255), (255, 255, 255))
    ring = El((19.5, 19.5, 31, 31)); erase = ImageChops.invert(ring)
    a = np.asarray(im).copy(); a[:, :, 3] = (a[:, :, 3] * (np.asarray(erase, float) / 255)).astype(np.uint8); im = Image.fromarray(a, 'RGBA')
    put(im, El((21.4, 21.4, 29.6, 29.6)), (59, 165, 93)); return im
def s_spotify(n):
    im = blank(); disc = El((1.5, 1.5, 30.5, 30.5)); g = glyph(n, 0.62)
    put(im, disc, (30, 215, 96)); two_tone(im, g, (10, 10, 10), (30, 215, 96), (30, 215, 96), (18, 110, 50), (10, 10, 10))
    return im
# ---- helpers shared by the glossy / pixel styles
def bbox(m):
    a = np.asarray(m); ys = np.nonzero(a.max(axis=1))[0]; xs = np.nonzero(a.max(axis=0))[0]
    return None if len(ys) == 0 else (xs[0] / K, ys[0] / K, (xs[-1] + 1) / K, (ys[-1] + 1) / K)
def pix(m, thr=110):
    """snap a mask to the 32x32 pixel grid (hard edges, no anti-aliasing)"""
    return m.resize((32, 32), Image.BOX).point(lambda v: 255 if v >= thr else 0).resize((N, N), Image.NEAREST)
def curved_gloss(im, m, a=0.7, frac=0.5):
    """Aqua highlight: a wide white ellipse over the top of the shape, fading out downwards"""
    b = bbox(m)
    if not b: return
    xa, ya, xb, yb = b; h = (yb - ya) * frac
    mm = mul(El((xa - (xb - xa) * 0.25, ya - h * 0.9, xb + (xb - xa) * 0.25, ya + h)), m)
    t = np.clip(1 - (np.arange(N) / K - ya) / max(h, 1e-6), 0, 1)[:, None]
    put(im, Image.fromarray((A(mm) * t * 255).astype(np.uint8)), (255, 255, 255), a)
def bounce(im, m, a=0.30):
    """soft reflected light along the bottom edge of a gel shape"""
    b = bbox(m)
    if not b: return
    _, ya, _, yb = b; band_ = mul(band(yb - 2.6, yb), m)
    t = np.clip((np.arange(N) / K - (yb - 2.6)) / 2.6, 0, 1)[:, None]
    put(im, Image.fromarray((A(band_) * t * 255).astype(np.uint8)), (255, 255, 255), a)

# colours per app for the glossy sets: role -> (top, bottom).  'acc' is a flat colour.
def C3(main, det, acc): return dict(main=main, det=det, acc=acc)
BLUE = ((126, 196, 255), (14, 76, 205)); SILVER = ((250, 252, 255), (150, 160, 182)); GRAPH = ((120, 128, 146), (28, 32, 44)); GREEN = ((166, 236, 100), (30, 132, 24))
ORANGE = ((255, 206, 96), (226, 96, 8)); RED = ((255, 150, 130), (200, 30, 24)); WHITE = ((255, 255, 255), (206, 214, 228)); DARK = ((86, 92, 108), (14, 16, 24)); NAVY = ((60, 112, 200), (10, 34, 100))
YEL = ((255, 240, 150), (236, 176, 40)); CYAN = ((150, 240, 255), (20, 150, 210)); PURPLE = ((214, 160, 255), (110, 46, 190))
GLOSSY = {
 'MEDIA': C3(BLUE, SILVER, (255, 255, 255)), 'JS': C3(SILVER, DARK, (236, 70, 64)), 'SNAKE': C3(GREEN, WHITE, (240, 60, 50)),
 'BREAKOUT': C3(ORANGE, GRAPH, (255, 255, 255)), 'CALC': C3(GRAPH, SILVER, (255, 160, 40)), 'INFO': C3(GRAPH, SILVER, (60, 150, 255)),
 'TETRIS': C3(BLUE, ORANGE, (120, 230, 255)), 'PONG': C3(SILVER, GRAPH, (255, 150, 40)), 'STOPWATCH': C3(SILVER, WHITE, (30, 36, 52)),
 'PIANO': C3(DARK, DARK, (250, 252, 255)), 'COLOR': C3(RED, GREEN, (60, 130, 250)), 'FILES': C3(BLUE, NAVY, (230, 244, 255)),
 'SETTINGS': C3(SILVER, (( 214, 220, 232), (120, 130, 150)), (70, 140, 245)), 'GB': C3(SILVER, GREEN, (170, 36, 90)),
}
GLOSSY_WIN7 = dict(GLOSSY,
 MEDIA=C3(ORANGE, ((255, 240, 190), (250, 160, 40)), (255, 255, 255)), FILES=C3(((250, 214, 110), (214, 150, 30)), YEL, (252, 252, 244)),
 SETTINGS=C3(((214, 226, 242), (96, 126, 168)), ((176, 196, 224), (74, 100, 140)), (230, 240, 255)), STOPWATCH=C3(DARK, WHITE, (24, 34, 54)),
 INFO=C3(((170, 184, 204), (48, 58, 80)), CYAN, (200, 212, 228)), COLOR=C3(((255, 120, 90), (210, 40, 20)), ((150, 226, 100), (50, 150, 30)), (70, 150, 250)),
 JS=C3(SILVER, DARK, (110, 210, 80)), CALC=C3(((200, 208, 222), (96, 106, 126)), WHITE, (70, 170, 255)))
def key_mix(c):
    return c

def s_aqua(n):
    """Mac OS X Tiger: candy-coloured gel objects, big curved gloss, soft shadow - no tile behind them"""
    im = blank(); g = glyph(n, 0.94); col = GLOSSY[n]
    put(im, shift(blur(g['all'], 0.8), 0, 1.3), (20, 36, 80), 0.38)
    for role in ('main', 'det'):
        m = g[role]
        if role == 'det': m = sub(m, g['acc'])
        top, bot = col[role]
        if np.asarray(m).max() == 0: continue
        put(im, grow(m, 0.55), darken(bot, 0.55)); b = bbox(m); grad(im, m, top, bot, b[1], b[3])
    put(im, g['acc'], col['acc']); put(im, edge(g['acc'], 0.35), darken(col['acc'], 0.35), 0.5)
    if n == 'PIANO': grad(im, g['det'], (96, 102, 120), (6, 8, 14), 8, 18)
    if n not in ('PIANO',): bounce(im, g['main'], 0.22)
    curved_gloss(im, sub(g['main'], g['acc']), 0.74, 0.5)
    if np.asarray(g['det']).max(): curved_gloss(im, sub(sub(g['det'], g['acc']), g['main']), 0.5, 0.45)
    return im

def s_win7(n):
    """Windows 7 Aero: translucent glass objects with a bright inner rim and a flat diagonal sheen"""
    im = blank(); g = glyph(n, 0.94); col = GLOSSY_WIN7[n]
    put(im, shift(blur(g['all'], 1.0), 0.6, 1.4), (0, 20, 50), 0.45)
    diag = Po([(0, 0), (32, 0), (32, 12), (0, 26)])
    for role in ('main', 'det'):
        m = g[role]
        if role == 'det': m = sub(m, g['acc'])
        top, bot = col[role]
        if np.asarray(m).max() == 0: continue
        b = bbox(m); put(im, grow(m, 0.6), (26, 44, 74)); put(im, grow(m, 0.25), (214, 230, 250), 0.9)
        grad(im, m, lighten(top, 0.12), darken(bot, 0.08), b[1], b[3])
        put(im, edge(m, 0.6), (255, 255, 255), 0.45)
        put(im, mul(mul(diag, m), band(b[1], b[1] + (b[3] - b[1]) * 0.62)), (255, 255, 255), 0.30)
    put(im, shift(g['acc'], 0, 0.5), darken(col['acc'], 0.6), 0.5); put(im, g['acc'], col['acc'])
    if n == 'PIANO': grad(im, g['det'], (96, 106, 126), (8, 12, 22), 8, 18)
    return im


BLK, GRY, SIL, WHT, NAV, BLU, TEAL, CY, YL, OLV, RD, MAR, GRN, LIM, MAG = (0,0,0),(128,128,128),(192,192,192),(255,255,255),(0,0,128),(0,0,255),(0,128,128),(0,255,255),(255,255,0),(128,128,0),(255,0,0),(128,0,0),(0,128,0),(0,255,0),(255,0,255)
W98 = {'MEDIA': (SIL, CY, YL), 'JS': (GRY, BLK, RD), 'SNAKE': (GRN, LIM, RD), 'BREAKOUT': (RD, SIL, WHT), 'CALC': (SIL, WHT, RD), 'INFO': (SIL, TEAL, GRY),
       'TETRIS': (BLU, YL, RD), 'PONG': (BLK, GRY, RD), 'STOPWATCH': (GRY, SIL, YL), 'PIANO': (GRY, BLK, WHT), 'COLOR': (RD, LIM, BLU), 'FILES': (OLV, YL, WHT),
       'SETTINGS': (GRY, SIL, WHT), 'GB': (SIL, TEAL, MAR)}
def s_win98(n):
    """Windows 98: no plate, flat 16-colour pixel art with a black outline and a white highlight edge, like the real desktop icons"""
    im = blank(); g = glyph(n, 0.96); P = {k: pix(v) for k, v in g.items()}
    c = W98[n]
    put(im, grow(P['all'], 1.0), (0, 0, 0))
    put(im, P['main'], c[0]); put(im, sub(P['det'], P['acc']), c[1]); put(im, P['acc'], c[2])
    if n == 'PIANO': put(im, P['det'], BLK)
    hi = sub(sub(P['main'], shift(P['main'], 1, 1)), P['det']); put(im, hi, (255, 255, 255))
    return im

# name, drawer, kind: 'smooth' (63 colours AA) | 'pixel' (hard edges, fixed palette) | 'dither1' (1-bit mac), bits
STYLES = [('AQUA', s_aqua, 'smooth', 8), ('TIGER', s_tiger, 'smooth', 8), ('OCEAN', s_ocean, 'smooth', 8), ('OLDMAC', s_oldmac, 'mac', 4), ('TERMINAL', s_terminal, 'smooth', 4),
          ('AMBER', s_amber, 'smooth', 4), ('GAMEBOY', s_gameboy, 'gb', 4), ('SYNTH', s_synth, 'smooth', 8), ('IOS', s_ios, 'smooth', 8),
          ('IOSDARK', s_iosdark, 'smooth', 8), ('XBOX', s_xbox, 'smooth', 8), ('STEAM', s_steam, 'smooth', 8), ('DISCORD', s_discord, 'smooth', 8),
          ('SPOTIFY', s_spotify, 'smooth', 8), ('WIN98', s_win98, 'win', 4), ('WIN7', s_win7, 'smooth', 8)]   # same order as ICS_AQUA.. in src/sprig.h

# ------------------------------------------------------------------ reduce / quantise
def reduce(im):
    a = np.asarray(im, float) / 255
    rgb = a[:, :, :3] * a[:, :, 3:4]
    box = lambda x: x.reshape(32, K, 32, K, -1).mean(axis=(1, 3))
    pa = box(a[:, :, 3:4])[:, :, 0]; prgb = box(rgb)
    out = np.where(pa[:, :, None] > 0.01, prgb / np.maximum(pa[:, :, None], 1e-6), 0)
    return (out * 255).astype(np.uint8), pa

BAYER = np.array([[0, 8, 2, 10], [12, 4, 14, 6], [3, 11, 1, 9], [15, 7, 13, 5]]) / 16.0
def quantise(rgb, alpha, ncol):
    opaque = alpha >= 0.5; flat = rgb.copy()
    flat[~opaque] = rgb[opaque].mean(axis=0).astype(np.uint8) if opaque.any() else (128, 128, 128)
    q = Image.fromarray(flat, 'RGB').quantize(colors=ncol, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    idx = np.array(q); pal = np.array(q.getpalette()[:ncol * 3], np.uint8).reshape(-1, 3)
    pal = np.vstack([pal, np.zeros((ncol - len(pal), 3), np.uint8)])[:ncol]
    return np.where(opaque, idx + 1, 0).astype(np.uint8), pal

def nearest(rgb, pal):
    d = ((rgb[:, :, None, :].astype(int) - np.array(pal)[None, None, :, :]) ** 2).sum(axis=3); return d.argmin(axis=2)

def finish(kind, bits, im):
    rgb, a = reduce(im); ncol = (63 if bits == 8 else 15)
    if kind == 'mac':   # pure black / white / dithered grey
        lum = rgb.astype(float).mean(axis=2) / 255; idx = np.zeros((32, 32), np.uint8); yy, xx = np.mgrid[0:32, 0:32]
        thr = BAYER[yy % 4, xx % 4]
        v = (lum * 0.999 > thr)  # ordered dither of the grey levels
        opaque = a >= 0.45; idx = np.where(opaque, np.where(v, 2, 1), 0).astype(np.uint8)
        return idx, np.array([(0, 0, 0), (255, 255, 255)], np.uint8)
    if kind in ('gb', 'win'):
        pal = [(15, 56, 15), (48, 98, 48), (139, 172, 15), (155, 188, 15)] if kind == 'gb' else \
              [(0, 0, 0), (128, 128, 128), (192, 192, 192), (255, 255, 255), (0, 0, 128), (0, 0, 255), (0, 128, 128), (0, 255, 255), (255, 255, 0), (128, 128, 0), (255, 0, 0), (128, 0, 0), (0, 128, 0), (0, 255, 0), (255, 0, 255)]
        idx = nearest(rgb, pal) + 1; idx = np.where(a >= 0.5, idx, 0).astype(np.uint8)
        return idx, np.array(pal, np.uint8)
    return quantise(rgb, a, ncol)

def rgb565(c): return ((int(c[0]) & 0xF8) << 8) | ((int(c[1]) & 0xFC) << 3) | (int(c[2]) >> 3)

def main():
    here = os.path.dirname(os.path.abspath(__file__)); prev = {}; out = ['/* generated by tools/make_iconsets.py - per-theme full-colour 32x32 launcher icons.',
        ' * px: ICON_COUNT icons in order (8 bpp: 1024 bytes each / 4 bpp: 512 bytes each, high nibble = left pixel); pal: per icon, index 0 = clear. */',
        '#pragma once', '#include <stdint.h>', 'typedef struct { const uint8_t *px; const uint16_t *pal; uint8_t bits; } IconSet;', '']
    total = 0
    for name, fn, kind, bits in STYLES:
        pals, datas, shots = [], [], []
        CUR_MAP.clear(); CUR_MAP.update(MAPS.get(name, {}))
        for n in ORDER:
            idx, pal = finish(kind, bits, fn(n)); ncol = 64 if bits == 8 else 16
            pals.append([0] + [rgb565(c) for c in pal] + [0] * (ncol - 1 - len(pal))); datas.append(idx)
            shots.append((idx, pal))
        npal = 64 if bits == 8 else 16
        out.append('static const uint16_t is_%s_pal[%d][%d] = {' % (name.lower(), len(ORDER), npal))
        for n, p in zip(ORDER, pals): out.append('  {' + ','.join('0x%04X' % v for v in p[:npal]) + '}, /* %s */' % n)
        out.append('};')
        per = 1024 if bits == 8 else 512
        out.append('static const uint8_t is_%s_px[%d][%d] = {' % (name.lower(), len(ORDER), per))
        for n, d in zip(ORDER, datas):
            flat = d.flatten()
            if bits == 4: flat = (flat[0::2] << 4) | flat[1::2]
            out.append('  {' + ','.join(str(int(v)) for v in flat) + '}, /* %s */' % n)
        out.append('};')
        total += len(ORDER) * (per + 2 * npal); prev[name] = shots
    out.append('')
    out.append('static const IconSet iconset_table[] = {')
    for name, _, _, bits in STYLES: out.append('  { &is_%s_px[0][0], &is_%s_pal[0][0], %d }, /* ICS_%s */' % (name.lower(), name.lower(), bits, name))
    out.append('};')
    open(os.path.join(here, '..', 'src', 'ui_iconsets.h'), 'w').write('\n'.join(out) + '\n')
    if '--preview' in sys.argv:
        path = sys.argv[sys.argv.index('--preview') + 1]; s = 3; cell = 34 * s
        bgs = {'AQUA': (238, 240, 244), 'WIN7': (36, 96, 168), 'TIGER': (20, 11, 4), 'OCEAN': (4, 12, 28), 'OLDMAC': (255, 255, 255), 'TERMINAL': (0, 0, 0), 'AMBER': (10, 5, 0), 'GAMEBOY': (155, 188, 15), 'SYNTH': (18, 6, 36),
               'IOS': (226, 232, 245), 'IOSDARK': (10, 10, 14), 'XBOX': (6, 10, 6), 'STEAM': (23, 29, 37), 'DISCORD': (54, 57, 63), 'SPOTIFY': (18, 18, 18), 'WIN98': (0, 128, 128)}
        sheet = Image.new('RGB', (len(ORDER) * cell, len(STYLES) * cell), (40, 40, 40))
        for r, (name, _, _, _) in enumerate(STYLES):
            for c, (idx, pal) in enumerate(prev[name]):
                img = np.zeros((32, 32, 3), np.uint8)
                for y in range(32):
                    for x in range(32):
                        i = idx[y, x]; img[y, x] = pal[i - 1] if i else bgs[name]
                sheet.paste(Image.fromarray(img).resize((32 * s, 32 * s), Image.NEAREST), (c * cell + s, r * cell + s))
        sheet.save(path)
    print('wrote src/ui_iconsets.h (%d bytes of icon data, %d sets)' % (total, len(STYLES)))

if __name__ == '__main__':
    main()
