/* RAM-backed stand-in for src/flashdisk.c so src/fs.c can be tested on a PC. */
#include "flashdisk.h"
#include "mock_disk.h"
#include <stdio.h>
#include <string.h>

static uint8_t mem[FS_SECTORS * 512u];
static uint32_t gen;

bool disk_init(void) { return true; }
bool disk_ok(void) { return true; }
void disk_read(uint32_t lba, uint8_t *dst) { memcpy(dst, disk_view(lba), 512); }
const uint8_t *disk_view(uint32_t lba) { static const uint8_t z[512]; return lba < FS_SECTORS ? mem + lba * 512u : z; }
bool disk_write(uint32_t lba, const uint8_t *src) { if (lba >= FS_SECTORS) return false; memcpy(mem + lba * 512u, src, 512); gen++; return true; }
void disk_flush(void) {}
void disk_poll(void) {}
uint32_t disk_gen(void) { return gen; }
const uint8_t *disk_flash_ptr(uint32_t lba) { return mem + lba * 512u; }

bool mock_load(const char *path) {
  FILE *f = fopen(path, "rb"); if (!f) return false;
  size_t n = fread(mem, 1, sizeof mem, f); fclose(f); gen++;
  return n == sizeof mem;
}
bool mock_save(const char *path) {
  FILE *f = fopen(path, "wb"); if (!f) return false;
  fwrite(mem, 1, sizeof mem, f); fclose(f); return true;
}
void mock_erase(void) { memset(mem, 0xFF, sizeof mem); gen++; }
