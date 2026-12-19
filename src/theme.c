/* Colour themes. Add one by appending a row; the settings app lists them automatically.
 * Field order: name, style, bg, panel, sel, acc, acc2, fg, dim, good, bad, dark, edge, icon, off, on_acc,
 *              hdr_a, hdr_b, ttl_bg, ttl_fg
 * Rules of thumb: fg must read on bg, panel and sel; on_acc must read on acc; ttl_fg must read on ttl_bg. */
#include "sprig.h"

#define K(r, g, b) RGB(r, g, b)
const Theme themes[] = {
  { "TIGER", STYLE_STRIPE,   /* the original orange / black */
    K(20,11,4), K(48,26,8), K(96,50,8), K(255,150,20), K(255,214,70), K(255,240,205), K(160,118,72), K(120,230,90), K(255,70,50),
    K(0,0,0), K(96,58,20), K(214,118,24), K(80,52,24), K(0,0,0), K(0,0,0), K(255,150,20), K(0,0,0), K(255,214,70), .iconset = ICS_TIGER, .selfx = SEL_GLOW },
  { "OCEAN", STYLE_STRIPE,
    K(4,12,28), K(10,28,56), K(16,56,110), K(40,150,255), K(130,210,255), K(225,240,255), K(100,140,185), K(90,230,160), K(255,90,90),
    K(2,6,16), K(30,70,130), K(60,150,230), K(30,50,80), K(2,6,16), K(2,6,16), K(40,150,255), K(2,6,16), K(130,210,255), .iconset = ICS_OCEAN, .selfx = SEL_GLOW },
  { "FULL COLOR", STYLE_AQUA, /* Mac OS X Tiger: pinstripe desktop, brushed-grey title bar with traffic lights, glossy blue selection */
    K(238,240,244), K(255,255,255), K(174,206,250), K(50,130,235), K(18,58,140), K(28,32,42), K(104,110,124), K(20,140,50), K(205,40,40),
    K(70,76,90), K(150,158,174), K(0,0,0), K(214,218,226), K(255,255,255), K(244,244,247), K(182,186,196), K(214,216,224), K(24,56,120), .iconset = ICS_AQUA, .selfx = SEL_GEL },
  { "OLD MAC", STYLE_PIN,    /* 1-bit Macintosh: white windows, black pinstripe title bars, dithered desktop */
    K(255,255,255), K(230,230,230), K(190,190,190), K(0,0,0), K(60,60,60), K(0,0,0), K(96,96,96), K(0,120,0), K(200,0,0),
    K(0,0,0), K(0,0,0), K(0,0,0), K(150,150,150), K(255,255,255), K(0,0,0), K(255,255,255), K(255,255,255), K(0,0,0), .iconset = ICS_OLDMAC, .selfx = SEL_INVERT },
  { "TERMINAL", STYLE_FLAT,  /* green phosphor */
    K(0,0,0), K(0,26,6), K(0,70,20), K(0,255,70), K(150,255,170), K(60,255,100), K(0,150,45), K(0,255,0), K(255,60,60),
    K(0,0,0), K(0,110,30), K(0,230,60), K(0,60,20), K(0,0,0), K(0,0,0), K(0,255,70), K(0,0,0), K(150,255,170), .iconset = ICS_TERMINAL, .selfx = SEL_BRACKET },
  { "AMBER", STYLE_FLAT,     /* amber phosphor */
    K(10,5,0), K(40,22,0), K(90,50,0), K(255,176,0), K(255,220,110), K(255,200,70), K(170,110,0), K(180,255,80), K(255,70,40),
    K(0,0,0), K(110,70,0), K(240,160,0), K(70,40,0), K(10,5,0), K(10,5,0), K(255,176,0), K(10,5,0), K(255,220,110), .iconset = ICS_AMBER, .selfx = SEL_BRACKET },
  { "GAME BOY", STYLE_FLAT,  /* four shades of pea green */
    K(155,188,15), K(139,172,15), K(190,218,60), K(15,56,15), K(48,98,48), K(15,56,15), K(48,98,48), K(48,98,48), K(15,56,15),
    K(15,56,15), K(48,98,48), K(15,56,15), K(120,150,15), K(155,188,15), K(15,56,15), K(139,172,15), K(15,56,15), K(155,188,15), .iconset = ICS_GAMEBOY, .selfx = SEL_RING },
  { "SYNTHWAVE", STYLE_STRIPE,
    K(18,6,36), K(40,14,70), K(88,26,110), K(255,60,180), K(80,230,255), K(250,230,255), K(150,110,190), K(80,255,160), K(255,90,90),
    K(8,2,16), K(120,40,160), K(230,80,190), K(70,40,100), K(8,2,16), K(8,2,16), K(255,60,180), K(8,2,16), K(80,230,255), .iconset = ICS_SYNTH, .selfx = SEL_GLOW },
  /* ---- app-icon themes (STYLE_APP): rounded tiles, white glyphs. Brand colours are in ui.c (app_tint). ---- */
  { "IOS", STYLE_APP,        /* light home screen, every app in its own brand colour */
    K(226,232,245), K(255,255,255), K(206,224,255), K(10,132,255), K(20,30,60), K(28,28,30), K(120,124,136), K(52,199,89), K(255,59,48),
    K(60,64,80), K(200,205,220), K(28,28,30), K(196,202,216), K(255,255,255), K(252,252,254), K(232,235,243), K(0,0,0), K(28,28,30), 0, .iconset = ICS_IOS, .selfx = SEL_RING },
  { "IOS DARK", STYLE_APP,
    K(10,10,14), K(28,28,32), K(48,48,56), K(10,132,255), K(235,235,245), K(245,245,250), K(140,140,150), K(48,209,88), K(255,69,58),
    K(0,0,0), K(50,50,58), K(255,255,255), K(60,60,68), K(255,255,255), K(34,34,40), K(18,18,22), K(0,0,0), K(245,245,250), 0, .iconset = ICS_IOSDARK, .selfx = SEL_RING },
  { "XBOX", STYLE_APP,       /* black + toxic green, translucent-case vibes: every tile green */
    K(6,10,6), K(18,28,18), K(30,70,30), K(155,220,40), K(190,235,90), K(220,245,200), K(100,130,80), K(155,220,40), K(240,70,50),
    K(0,0,0), K(40,80,30), K(0,0,0), K(30,50,24), K(0,0,0), K(34,78,24), K(8,20,6), K(0,0,0), K(190,235,90), K(86,150,24), .iconset = ICS_XBOX, .selfx = SEL_GLOW },
  { "STEAM", STYLE_APP,      /* slate blue library */
    K(23,29,37), K(33,43,56), K(48,67,90), K(102,192,244), K(199,213,224), K(199,213,224), K(110,130,150), K(164,208,7), K(224,70,50),
    K(10,14,20), K(50,66,86), K(255,255,255), K(40,52,68), K(23,29,37), K(52,68,90), K(27,40,56), K(0,0,0), K(199,213,224), K(42,71,94), .iconset = ICS_STEAM, .selfx = SEL_PILL },
  { "DISCORD", STYLE_APP,    /* blurple on charcoal */
    K(54,57,63), K(47,49,54), K(66,70,77), K(88,101,242), K(255,255,255), K(220,221,222), K(142,146,151), K(59,165,93), K(237,66,69),
    K(32,34,37), K(66,70,77), K(255,255,255), K(80,84,92), K(255,255,255), K(47,49,54), K(32,34,37), K(0,0,0), K(255,255,255), K(88,101,242), .iconset = ICS_DISCORD, .selfx = SEL_PILL },
  { "SPOTIFY", STYLE_FLAT,   /* black + green, flat bar */
    K(18,18,18), K(40,40,40), K(62,62,62), K(30,215,96), K(255,255,255), K(255,255,255), K(160,160,160), K(30,215,96), K(255,80,80),
    K(0,0,0), K(70,70,70), K(30,215,96), K(60,60,60), K(0,0,0), K(0,0,0), K(30,215,96), K(0,0,0), K(30,215,96), 0, .iconset = ICS_SPOTIFY, .selfx = SEL_PILL },
  { "WIN 98", STYLE_FLAT,    /* teal desktop, navy title bar */
    K(0,128,128), K(0,98,108), K(0,0,128), K(0,0,128), K(255,255,255), K(255,255,255), K(176,220,220), K(120,255,120), K(255,90,90),
    K(0,0,0), K(192,192,192), K(255,255,255), K(0,80,90), K(255,255,255), K(0,0,128), K(16,132,208), K(0,0,128), K(255,255,255), 0, .iconset = ICS_WIN98, .selfx = SEL_DOTTED },
  { "WINDOWS 7", STYLE_APP,  /* Aero: glass-blue desktop, translucent title bar, glossy Media Player orb */
    K(30,88,160), K(40,104,180), K(110,170,235), K(80,170,255), K(255,255,255), K(255,255,255), K(176,206,240), K(120,224,90), K(255,92,72),
    K(6,26,56), K(150,196,240), K(255,255,255), K(48,100,170), K(0,24,64), K(0,24,64), K(96,160,226), K(40,98,176), K(255,255,255), 0, .iconset = ICS_WIN7, .selfx = SEL_AERO },
};
const int theme_count = (int)(sizeof themes / sizeof themes[0]);
const Theme *theme = &themes[0];

void theme_set(int i) {
  if (i < 0 || i >= theme_count) i = 0;
  theme = &themes[i];
}
