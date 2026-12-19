/* SD / SDHC / SDXC over SPI. Init: CMD0, CMD8, ACMD41, CMD58, CMD9 (capacity). Blocks: CMD17 / CMD24.
 * The bus is shared with the ST7735: we slow it down for the card and hand it back with gfx_spi_restore().
 * The display keeps its own CS, so as long as SD CS is high the card ignores display traffic. */
#include "sd.h"
#include "sprig.h"
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "hardware/gpio.h"

#define SPI spi0
#define SD_HZ 4000000u /* conservative default: more tolerant of long shared SPI wiring */
#define NSLOT 6

static bool present, hc;
static uint32_t nsec, gen, tick, last_write_ms, hz_now = SD_HZ, io_err;
static struct { int32_t lba; bool dirty; uint32_t used; uint8_t d[512]; } slot[NSLOT];
static const uint8_t zero_sector[512];

static inline uint8_t xfer(uint8_t b) { uint8_t r; spi_write_read_blocking(SPI, &b, &r, 1); return r; }
static inline void sel(void) { gpio_put(PIN_CS, 1); gpio_put(PIN_SD_CS, 0); }
static inline void desel(void) { gpio_put(PIN_SD_CS, 1); xfer(0xFF); }
static bool expired(uint32_t t0, uint32_t ms) { return (uint32_t)(time_us_32() - t0) > ms * 1000u; }

static void bus_take(uint32_t hz) {
  spi_set_baudrate(SPI, hz);
  spi_set_format(SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
}

static bool wait_ready(uint32_t ms) {
  uint32_t t0 = time_us_32();
  while (xfer(0xFF) != 0xFF) if (expired(t0, ms)) return false;
  return true;
}

static uint8_t command(uint8_t c, uint32_t arg) {
  if (c != 0 && !wait_ready(500)) return 0xFF;
  uint8_t crc = c == 0 ? 0x95 : c == 8 ? 0x87 : 0x01; /* CRC is only checked for CMD0/CMD8 in SPI mode */
  uint8_t p[6] = {(uint8_t)(0x40 | c), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8), (uint8_t)arg, crc};
  spi_write_blocking(SPI, p, 6);
  uint8_t r = 0xFF;
  for (int i = 0; i < 10 && (r & 0x80); i++) r = xfer(0xFF);
  return r;
}
static uint8_t acommand(uint8_t c, uint32_t arg) {
  uint8_t r = command(55, 0);
  return r > 1 ? r : command(c, arg);
}

static bool read_data(uint8_t *dst, int n) { /* wait for the 0xFE start token, then n bytes + CRC */
  uint32_t t0 = time_us_32(); uint8_t t;
  do t = xfer(0xFF); while (t == 0xFF && !expired(t0, 200));
  if (t != 0xFE) return false;
  spi_read_blocking(SPI, 0xFF, dst, (size_t)n);
  xfer(0xFF); xfer(0xFF);
  return true;
}

bool sd_init(void) {
  present = false; hc = false; nsec = 0; hz_now = SD_HZ; io_err = 0;
  for (int i = 0; i < NSLOT; i++) { slot[i].lba = -1; slot[i].dirty = false; slot[i].used = 0; }
  gpio_init(PIN_SD_CS); gpio_set_dir(PIN_SD_CS, GPIO_OUT); gpio_put(PIN_SD_CS, 1);
  gpio_set_function(PIN_SD_MISO, GPIO_FUNC_SPI);
  gpio_pull_up(PIN_SD_MISO);
  bus_take(400000);
  gpio_put(PIN_CS, 1);
  uint8_t ff[10]; memset(ff, 0xFF, sizeof ff);
  spi_write_blocking(SPI, ff, sizeof ff); /* 80 clocks with CS high wakes the card into SPI mode */

  bool ok = false, v2 = false;
  uint8_t r;
  uint32_t t0;
  sel();
  for (int i = 0; i < 5 && !ok; i++) ok = command(0, 0) == 1;
  if (!ok) goto out;
  ok = false;
  r = command(8, 0x1AA);
  if (r == 1) { /* v2 card: echo the voltage + check pattern */
    uint8_t r7[4]; for (int i = 0; i < 4; i++) r7[i] = xfer(0xFF);
    if (r7[2] != 0x01 || r7[3] != 0xAA) goto out;
    v2 = true;
  } else if (!(r & 4)) goto out; /* neither "idle" nor "illegal command": not an SD card */
  t0 = time_us_32();
  for (;;) {
    r = acommand(41, v2 ? 0x40000000u : 0);
    if (r == 0) break;
    if (r > 1 || expired(t0, 1500)) goto out;
    sleep_ms(5);
  }
  if (v2) {
    if (command(58, 0) != 0) goto out;
    uint8_t ocr[4]; for (int i = 0; i < 4; i++) ocr[i] = xfer(0xFF);
    hc = (ocr[0] & 0x40) != 0;
  }
  if (!hc && command(16, 512) != 0) goto out;
  {
    uint8_t csd[16];
    if (command(9, 0) != 0 || !read_data(csd, 16)) goto out;
    if ((csd[0] >> 6) == 1) { /* CSD v2: (C_SIZE + 1) * 512 KB */
      uint32_t c = ((uint32_t)(csd[7] & 0x3F) << 16) | ((uint32_t)csd[8] << 8) | csd[9];
      nsec = (c + 1) * 1024u;
    } else {                  /* CSD v1 */
      uint32_t bl = csd[5] & 15;
      uint32_t c = ((uint32_t)(csd[6] & 3) << 10) | ((uint32_t)csd[7] << 2) | (csd[8] >> 6);
      uint32_t m = ((csd[9] & 3) << 1) | (csd[10] >> 7);
      uint64_t bytes = (uint64_t)(c + 1) << (m + 2);
      bytes <<= bl;
      nsec = (uint32_t)(bytes / 512);
    }
  }
  ok = nsec > 0;
out:
  desel();
  gfx_spi_restore();
  present = ok;
  gen++;
  return ok;
}

bool sd_present(void) { return present; }
uint32_t sd_sectors(void) { return nsec; }
uint32_t sd_gen(void) { return gen; }
uint32_t sd_errors(void) { return io_err; }

static bool rd_block(uint32_t lba, uint8_t *dst) {
  /* A block that will not read at full speed is retried, then the bus is slowed down (4 -> 1 MHz) and kept
   * there: long wires / marginal cards fail at speed and used to look like an empty, unformatted card. */
  for (int pass = 0; pass < 3; pass++) {
    for (int tries = 0; tries < 3; tries++) {
      bool ok = false;
      bus_take(hz_now);
      sel();
      if (command(17, hc ? lba : lba * 512u) == 0) ok = read_data(dst, 512);
      desel();
      gfx_spi_restore();
      if (ok) return true;
    }
    if (hz_now <= 1000000u) break;
    hz_now = hz_now > 4000000u ? 4000000u : 1000000u;
  }
  io_err++;
  return false;
}

static bool wr_block(uint32_t lba, const uint8_t *src) {
  bool ok = false;
  for (int tries = 0; tries < 3 && !ok; tries++) {
    bus_take(hz_now);
    sel();
    if (command(24, hc ? lba : lba * 512u) == 0) {
      xfer(0xFF);
      xfer(0xFE);
      spi_write_blocking(SPI, src, 512);
      xfer(0xFF); xfer(0xFF);
      ok = (xfer(0xFF) & 0x1F) == 0x05 && wait_ready(500);
    }
    desel();
    gfx_spi_restore();
  }
  if (!ok) io_err++;
  return ok;
}

static int victim(void) { /* free slot, else least-recently-used clean one, else LRU dirty (written back) */
  int v = -1;
  for (int i = 0; i < NSLOT; i++) if (slot[i].lba < 0) return i;
  for (int i = 0; i < NSLOT; i++) if (!slot[i].dirty && (v < 0 || slot[i].used < slot[v].used)) v = i;
  if (v >= 0) return v;
  v = 0;
  for (int i = 1; i < NSLOT; i++) if (slot[i].used < slot[v].used) v = i;
  if (!wr_block((uint32_t)slot[v].lba, slot[v].d)) return -1;
  slot[v].dirty = false;
  return v;
}

const uint8_t *sd_view(uint32_t lba) {
  if (!present || lba >= nsec) return zero_sector;
  for (int i = 0; i < NSLOT; i++) if (slot[i].lba == (int32_t)lba) { slot[i].used = ++tick; return slot[i].d; }
  int v = victim();
  if (v < 0) return zero_sector;
  slot[v].lba = -1;
  if (!rd_block(lba, slot[v].d)) return zero_sector;
  slot[v].lba = (int32_t)lba; slot[v].dirty = false; slot[v].used = ++tick;
  return slot[v].d;
}

bool sd_write(uint32_t lba, const uint8_t *src) {
  if (!present || lba >= nsec) return false;
  int v = -1;
  for (int i = 0; i < NSLOT; i++) if (slot[i].lba == (int32_t)lba) v = i;
  if (v < 0) { v = victim(); if (v < 0) return false; }
  memcpy(slot[v].d, src, 512);
  slot[v].lba = (int32_t)lba; slot[v].dirty = true; slot[v].used = ++tick;
  gen++;
  last_write_ms = to_ms_since_boot(get_absolute_time());
  return true;
}

bool sd_flush(void) {
  bool ok = true;
  for (int i = 0; i < NSLOT; i++) {
    if (slot[i].lba >= 0 && slot[i].dirty) {
      if (wr_block((uint32_t)slot[i].lba, slot[i].d)) slot[i].dirty = false;
      else ok = false; /* keep the dirty cache entry so a later flush can retry */
    }
  }
  return ok;
}

void sd_poll(void) {
  if (!present) return;
  bool any = false;
  for (int i = 0; i < NSLOT; i++) any |= slot[i].dirty;
  if (any && to_ms_since_boot(get_absolute_time()) - last_write_ms > 300) sd_flush();
}
