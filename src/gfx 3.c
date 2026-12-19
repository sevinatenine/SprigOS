#include "sprig.h"
#include "hardware/spi.h"
#include "hardware/gpio.h"
#include "pico/stdlib.h"
#include "hardware/pwm.h"
#include "hardware/dma.h"

uint16_t fb[SW * SH]; /* 40 KB, RGB565 */

static void cmd(uint8_t c, const uint8_t *d, int n) {
  spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  gpio_put(PIN_DC, 0); gpio_put(PIN_CS, 0);
  spi_write_blocking(spi0, &c, 1);
  gpio_put(PIN_DC, 1);
  if (n) spi_write_blocking(spi0, d, n);
  gpio_put(PIN_CS, 1);
}

#define CMD(c, ...) do { const uint8_t d_[] = {__VA_ARGS__}; cmd(c, d_, sizeof d_); } while (0)

/* Init sequence ported from the stock Sprig firmware (ST7735_TFT.h); only MADCTL/window differ (landscape). */
void gfx_init(void) {
  spi_init(spi0, 30 * 1000 * 1000);
  gpio_set_function(PIN_SCK, GPIO_FUNC_SPI);
  gpio_set_function(PIN_MOSI, GPIO_FUNC_SPI);
  int outs[] = {PIN_CS, PIN_DC, PIN_RST, PIN_SD_CS};
  for (int i = 0; i < 4; i++) { gpio_init(outs[i]); gpio_set_dir(outs[i], GPIO_OUT); }
  gpio_put(PIN_CS, 1); gpio_put(PIN_SD_CS, 1); /* both devices share the bus: keep the SD card deselected */
  gpio_put(PIN_RST, 1); sleep_ms(10);
  gpio_put(PIN_RST, 0); sleep_ms(10);
  gpio_put(PIN_RST, 1); sleep_ms(10);

  cmd(0x01, 0, 0); sleep_ms(150);                      /* software reset */
  cmd(0x11, 0, 0); sleep_ms(500);                      /* sleep out */
  CMD(0xB1, 0x01, 0x2C, 0x2D);                         /* FRMCTR1 */
  CMD(0xB2, 0x01, 0x2C, 0x2D);                         /* FRMCTR2 */
  CMD(0xB3, 0x01, 0x2C, 0x2D, 0x01, 0x2C, 0x2D);       /* FRMCTR3 */
  CMD(0xB4, 0x07);                                     /* INVCTR */
  CMD(0xC0, 0xA2, 0x02, 0x84);                         /* PWCTR1 */
  CMD(0xC1, 0xC5);                                     /* PWCTR2 */
  CMD(0xC2, 0x0A, 0x00);                               /* PWCTR3 */
  CMD(0xC3, 0x8A, 0x2A);                               /* PWCTR4 */
  CMD(0xC4, 0x8A, 0xEE);                               /* PWCTR5 */
  CMD(0xC5, 0x0E);                                     /* VMCTR1 */
  CMD(0xE0, 0x02,0x1C,0x07,0x12,0x37,0x32,0x29,0x2D,0x29,0x25,0x2B,0x39,0x00,0x01,0x03,0x10); /* gamma + */
  CMD(0xE1, 0x03,0x1D,0x07,0x06,0x2E,0x2C,0x29,0x2D,0x2E,0x2E,0x37,0x3F,0x00,0x00,0x02,0x10); /* gamma - */
  cmd(LCD_INVERT ? 0x21 : 0x20, 0, 0);
  CMD(0x36, LCD_MADCTL);
  CMD(0x3A, 0x05);                                     /* 16-bit colour */
  cmd(0x13, 0, 0); sleep_ms(10);                       /* normal mode */
  cmd(0x29, 0, 0); sleep_ms(100);                      /* display on */
  gfx_set_brightness(6);
  gfx_clear(0); gfx_flush();
}

void gfx_spi_restore(void) { spi_set_baudrate(spi0, 30 * 1000 * 1000); }

void gfx_set_brightness(int level) { /* PWM on the backlight pin; gamma-ish steps so the low end is usable */
  static const uint8_t duty[10] = {6, 12, 22, 36, 54, 76, 102, 133, 178, 255};
  static bool init;
  if (level < 1) level = 1;
  if (level > 10) level = 10;
  if (!init) {
    gpio_set_function(PIN_BL, GPIO_FUNC_PWM);
    pwm_config c = pwm_get_default_config();
    pwm_config_set_wrap(&c, 255);
    pwm_config_set_clkdiv(&c, 16.0f); /* ~49 kHz at 200 MHz: no flicker */
    pwm_init(pwm_gpio_to_slice_num(PIN_BL), &c, true);
    init = true;
  }
  pwm_set_gpio_level(PIN_BL, duty[level - 1]);
}

static uint32_t last_hash; static bool have_hash;
#define last_hash_valid_clear() (have_hash = false) /* a DMA frame is not hashed: forget the last hash */

/* Non-blocking flush: the frame goes out over SPI by DMA while the CPU keeps working (the Game Boy core emulates its
 * next, undrawn frame during the ~13 ms transfer). Rules while a transfer is in flight:
 *  - do not draw into fb (it is the DMA source),
 *  - anything that touches SPI0 (SD card) must call gfx_flush_wait() first; sd.c's bus_take() and gfx_flush() do. */
static int dma_ch = -1;
static bool dma_busy;

static void spi_settle(void) { /* TX FIFO empty, shifter idle, RX FIFO drained (the panel never answers, but RX still fills) */
  while (spi_is_readable(spi0)) (void)spi_get_hw(spi0)->dr;
  while (spi_get_hw(spi0)->sr & SPI_SSPSR_BSY_BITS) tight_loop_contents();
  while (spi_is_readable(spi0)) (void)spi_get_hw(spi0)->dr;
  spi_get_hw(spi0)->icr = SPI_SSPICR_RORIC_BITS;
}

void gfx_flush_wait(void) {
  if (!dma_busy) return;
  dma_channel_wait_for_finish_blocking(dma_ch);
  spi_settle();
  gpio_put(PIN_CS, 1);
  dma_busy = false;
}

void gfx_flush_start(void) {
  gfx_flush_wait();
  if (dma_ch < 0) dma_ch = dma_claim_unused_channel(true);
  static const uint8_t ca[] = {0, 0, 0, SW - 1}, ra[] = {0, 0, 0, SH - 1};
  cmd(0x2A, ca, 4); cmd(0x2B, ra, 4);
  spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  uint8_t c = 0x2C;
  gpio_put(PIN_DC, 0); gpio_put(PIN_CS, 0);
  spi_write_blocking(spi0, &c, 1);
  gpio_put(PIN_DC, 1);
  spi_set_format(spi0, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  dma_channel_config cc = dma_channel_get_default_config(dma_ch);
  channel_config_set_transfer_data_size(&cc, DMA_SIZE_16);
  channel_config_set_dreq(&cc, spi_get_dreq(spi0, true));
  channel_config_set_read_increment(&cc, true);
  channel_config_set_write_increment(&cc, false);
  dma_channel_configure(dma_ch, &cc, &spi_get_hw(spi0)->dr, fb, SW * SH, true);
  dma_busy = true;
  last_hash_valid_clear();
}

void gfx_flush(void) {
  gfx_flush_wait();
  /* A static screen (menus, paused apps, most of the launcher) needs no SPI traffic at all: the panel keeps its image.
   * Hash the frame (20 K words, well under a millisecond) and skip the ~13 ms transfer when nothing changed. */
  uint32_t h = 2166136261u;
  const uint32_t *w = (const uint32_t *)fb;
  for (int i = 0; i < SW * SH / 2; i++) h = (h ^ w[i]) * 16777619u;
  if (have_hash && h == last_hash) return;
  last_hash = h; have_hash = true;
  static const uint8_t ca[] = {0, 0, 0, SW - 1}, ra[] = {0, 0, 0, SH - 1};
  cmd(0x2A, ca, 4); cmd(0x2B, ra, 4);
  spi_set_format(spi0, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
  uint8_t c = 0x2C;
  gpio_put(PIN_DC, 0); gpio_put(PIN_CS, 0);
  spi_write_blocking(spi0, &c, 1);
  gpio_put(PIN_DC, 1);
  spi_set_format(spi0, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST); /* 16-bit frames: no byte swapping */
  spi_write16_blocking(spi0, fb, SW * SH);
  gpio_put(PIN_CS, 1);
}

void gfx_clear(uint16_t c) { for (int i = 0; i < SW * SH; i++) fb[i] = c; }
void gfx_px(int x, int y, uint16_t c) { if ((unsigned)x < SW && (unsigned)y < SH) fb[y * SW + x] = c; }

void gfx_rect(int x, int y, int w, int h, uint16_t c) {
  int x1 = x + w, y1 = y + h;
  if (x < 0) x = 0;
  if (y < 0) y = 0;
  if (x1 > SW) x1 = SW;
  if (y1 > SH) y1 = SH;
  for (int j = y; j < y1; j++) for (int i = x; i < x1; i++) fb[j * SW + i] = c;
}
void gfx_box(int x, int y, int w, int h, uint16_t c) {
  gfx_rect(x, y, w, 1, c); gfx_rect(x, y + h - 1, w, 1, c);
  gfx_rect(x, y, 1, h, c); gfx_rect(x + w - 1, y, 1, h, c);
}

/* 5x7 font, ASCII 32..95 (lowercase is drawn as uppercase). Column-major, bit0 = top. */
static const uint8_t font[64][5] = {
 {0x00,0x00,0x00,0x00,0x00},{0x00,0x00,0x5F,0x00,0x00},{0x00,0x07,0x00,0x07,0x00},{0x14,0x7F,0x14,0x7F,0x14},
 {0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,0x08,0x64,0x62},{0x36,0x49,0x55,0x22,0x50},{0x00,0x05,0x03,0x00,0x00},
 {0x00,0x1C,0x22,0x41,0x00},{0x00,0x41,0x22,0x1C,0x00},{0x14,0x08,0x3E,0x08,0x14},{0x08,0x08,0x3E,0x08,0x08},
 {0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x08,0x08,0x08},{0x00,0x60,0x60,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},
 {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},
 {0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},
 {0x36,0x49,0x49,0x49,0x36},{0x06,0x49,0x49,0x29,0x1E},{0x00,0x36,0x36,0x00,0x00},{0x00,0x56,0x36,0x00,0x00},
 {0x08,0x14,0x22,0x41,0x00},{0x14,0x14,0x14,0x14,0x14},{0x00,0x41,0x22,0x14,0x08},{0x02,0x01,0x51,0x09,0x06},
 {0x32,0x49,0x79,0x41,0x3E},{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
 {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},{0x3E,0x41,0x49,0x49,0x7A},
 {0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},{0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},
 {0x7F,0x40,0x40,0x40,0x40},{0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
 {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},
 {0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},
 {0x63,0x14,0x08,0x14,0x63},{0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},{0x00,0x7F,0x41,0x41,0x00},
 {0x02,0x04,0x08,0x10,0x20},{0x00,0x41,0x41,0x7F,0x00},{0x04,0x02,0x01,0x02,0x04},{0x40,0x40,0x40,0x40,0x40},
};

void gfx_text_s(int x, int y, const char *s, uint16_t c, int sc) {
  for (; *s; s++, x += 6 * sc) {
    int ch = *s;
    if (ch >= 'a' && ch <= 'z') ch -= 32;
    if (ch < 32 || ch > 95) ch = '?';
    const uint8_t *g = font[ch - 32];
    for (int cx = 0; cx < 5; cx++)
      for (int cy = 0; cy < 7; cy++)
        if (g[cx] & (1 << cy)) gfx_rect(x + cx * sc, y + cy * sc, sc, sc, c);
  }
}
void gfx_text(int x, int y, const char *s, uint16_t c) { gfx_text_s(x, y, s, c, 1); }