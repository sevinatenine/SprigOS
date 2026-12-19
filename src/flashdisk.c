#include "flashdisk.h"
#include <string.h>
#if FLASH_DRIVE
#include "pico/stdlib.h"
#include "pico/flash.h"
#include "hardware/flash.h"

extern char __flash_binary_end;

#define NSLOT 4 /* 4 x 4 KB write-back cache: FAT + directory + data sectors can all stay hot */
typedef struct { int32_t sec; bool dirty; uint32_t used; uint8_t d[4096] __attribute__((aligned(4))); } Slot;
static Slot slot[NSLOT];
static uint32_t tick, gen, last_write_ms;
static bool ok;
static const uint8_t zero_sector[512];

#define FLASH_PTR(sec) ((const uint8_t *)(XIP_BASE + FS_OFFSET + (uint32_t)(sec) * 4096u))

bool disk_init(void) {
  ok = (uintptr_t)&__flash_binary_end <= (uintptr_t)(XIP_BASE + SETTINGS_OFFSET);
  for (int i = 0; i < NSLOT; i++) { slot[i].sec = -1; slot[i].dirty = false; slot[i].used = 0; }
  return ok;
}
bool disk_ok(void) { return ok; }
uint32_t disk_gen(void) { return gen; }
const uint8_t *disk_flash_ptr(uint32_t lba) { return FLASH_PTR(0) + lba * 512u; }

static struct { uint32_t off; const uint8_t *data; } job;
static void do_flash(void *unused) {
  (void)unused;
  flash_range_erase(job.off, 4096);
  flash_range_program(job.off, job.data, 4096);
}

static bool flush_slot(Slot *s) {
  if (!s->dirty) return true;
  if (memcmp(FLASH_PTR(s->sec), s->d, 4096) != 0) { /* skip erase+program when nothing really changed */
    job.off = FS_OFFSET + (uint32_t)s->sec * 4096u;
    job.data = s->d;
    if (flash_safe_execute(do_flash, NULL, 1000) != PICO_OK) return false;
  }
  s->dirty = false;
  return true;
}

void disk_flush(void) { for (int i = 0; i < NSLOT; i++) flush_slot(&slot[i]); }

const uint8_t *disk_view(uint32_t lba) {
  if (lba >= FS_SECTORS) return zero_sector;
  int32_t sec = (int32_t)(lba / 8);
  for (int i = 0; i < NSLOT; i++) if (slot[i].sec == sec) return slot[i].d + (lba % 8) * 512u;
  return disk_flash_ptr(lba);
}
void disk_read(uint32_t lba, uint8_t *dst) { memcpy(dst, disk_view(lba), 512); }

static Slot *get_slot(int32_t sec) {
  for (int i = 0; i < NSLOT; i++) if (slot[i].sec == sec) return &slot[i];
  Slot *v = NULL;
  for (int i = 0; i < NSLOT && !v; i++) if (slot[i].sec < 0) v = &slot[i];
  for (int i = 0; i < NSLOT; i++) if (!v || (!slot[i].dirty && (v->dirty || slot[i].used < v->used))) { if (!slot[i].dirty) v = &slot[i]; }
  if (!v) { /* everything dirty: evict the least recently used one */
    v = &slot[0];
    for (int i = 1; i < NSLOT; i++) if (slot[i].used < v->used) v = &slot[i];
    if (!flush_slot(v)) return NULL;
  }
  memcpy(v->d, FLASH_PTR(sec), 4096);
  v->sec = sec; v->dirty = false;
  return v;
}

bool disk_write(uint32_t lba, const uint8_t *src) {
  if (!ok || lba >= FS_SECTORS) return false;
  Slot *s = get_slot((int32_t)(lba / 8));
  if (!s) return false;
  memcpy(s->d + (lba % 8) * 512u, src, 512);
  s->dirty = true; s->used = ++tick;
  gen++;
  last_write_ms = to_ms_since_boot(get_absolute_time());
  return true;
}

void disk_poll(void) {
  bool any = false;
  for (int i = 0; i < NSLOT; i++) any |= slot[i].dirty;
  if (any && to_ms_since_boot(get_absolute_time()) - last_write_ms > 300) disk_flush();
}
#else /* FLASH_DRIVE 0: no flash drive, nothing to cache (saves 16 KB of RAM) */
static const uint8_t zero_sector[512];
bool disk_init(void) { return false; }
bool disk_ok(void) { return false; }
uint32_t disk_gen(void) { return 0; }
const uint8_t *disk_flash_ptr(uint32_t lba) { (void)lba; return zero_sector; }
const uint8_t *disk_view(uint32_t lba) { (void)lba; return zero_sector; }
void disk_read(uint32_t lba, uint8_t *dst) { (void)lba; memset(dst, 0, 512); }
bool disk_write(uint32_t lba, const uint8_t *src) { (void)lba; (void)src; return false; }
void disk_flush(void) {}
void disk_poll(void) {}
#endif
