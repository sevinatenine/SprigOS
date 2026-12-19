/* RAM-backed stand-in for src/sd.c so fs.c can be tested on a PC with an SD-card-sized image. */
#include "sd.h"
#include "mock_disk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint8_t *mem; static uint32_t n, gen; static bool ok;
bool sd_init(void) { gen++; return ok; }
bool sd_present(void) { return ok; }
uint32_t sd_sectors(void) { return n; }
const uint8_t *sd_view(uint32_t lba) { static const uint8_t z[512]; return ok && lba < n ? mem + lba * 512u : z; }
bool sd_write(uint32_t lba, const uint8_t *s) { if (!ok || lba >= n) return false; memcpy(mem + lba * 512u, s, 512); gen++; return true; }
bool sd_flush(void) { return true; }
void sd_poll(void) {}
uint32_t sd_gen(void) { return gen; }
uint32_t sd_errors(void) { return 0; }

bool mock_sd_load(const char *path) {
  FILE *f = fopen(path, "rb"); if (!f) return false;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  free(mem); mem = malloc((size_t)sz); n = (uint32_t)(sz / 512);
  ok = fread(mem, 1, (size_t)sz, f) == (size_t)sz; fclose(f); gen++;
  return ok;
}
bool mock_sd_save(const char *path) { FILE *f = fopen(path, "wb"); if (!f) return false; fwrite(mem, 1, (size_t)n * 512, f); fclose(f); return true; }
