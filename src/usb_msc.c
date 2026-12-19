/* USB mass-storage callbacks: the host sees the flash drive as a 512-byte-sector disk. */
#include "tusb.h"
#include "flashdisk.h"
#include "sd.h"
#include <string.h>

#define SCSI_SYNC_CACHE_10 0x35
#define SCSI_PREVENT_ALLOW_REMOVAL 0x1E

/* The computer sees the microSD card (or, with FLASH_DRIVE 1, the flash drive). All of this runs from tud_task() on core 0. */
#if FLASH_DRIVE
#define MED_OK() disk_ok()
#define MED_SECTORS() FS_SECTORS
#define MED_VIEW(l) disk_view(l)
#define MED_WRITE(l, p) disk_write(l, p)
#define MED_FLUSH() disk_flush()
#else
#define MED_OK() sd_present()
#define MED_SECTORS() sd_sectors()
#define MED_VIEW(l) sd_view(l)
#define MED_WRITE(l, p) sd_write(l, p)
#define MED_FLUSH() sd_flush()
#endif

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4]) {
  (void)lun;
  memcpy(vendor_id, "SPRIG   ", 8);
  memcpy(product_id, "SPRIG DRIVE     ", 16);
  memcpy(product_rev, "1.0 ", 4);
}
bool tud_msc_test_unit_ready_cb(uint8_t lun) {
  if (!MED_OK()) { tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3A, 0x00); return false; } /* medium not present */
  return true;
}
void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size) {
  (void)lun; *block_count = MED_OK() ? MED_SECTORS() : 0; *block_size = 512;
}
bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
  (void)lun; (void)power_condition; (void)start;
  if (load_eject) {
#if FLASH_DRIVE
    MED_FLUSH();
#else
    uint32_t before = sd_errors();
    MED_FLUSH(); /* host ejected: commit every cached sector before Windows/macOS unmounts */
    if (sd_errors() != before) return false;
#endif
  }
  return true;
}
int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize) {
  (void)lun;
  uint8_t *p = (uint8_t *)buffer;
  uint32_t errors_before = 0;
#if !FLASH_DRIVE
  errors_before = sd_errors();
#endif
  uint32_t pos = offset;
  while (pos < offset + bufsize) {
    uint32_t sec = lba + pos / 512, o = pos % 512, n = 512 - o;
    if (n > offset + bufsize - pos) n = offset + bufsize - pos;
    if (sec >= MED_SECTORS()) return -1;
    memcpy(p, MED_VIEW(sec) + o, n);
#if !FLASH_DRIVE
    if (sd_errors() != errors_before) {
      tud_msc_set_sense(lun, SCSI_SENSE_MEDIUM_ERROR, 0x11, 0x00);
      return -1;
    }
#endif
    p += n; pos += n;
  }
  return (int32_t)bufsize;
}
int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize) {
  (void)lun;
  if (offset % 512 || bufsize % 512) return -1; /* EP buffer is 512 bytes, so this always holds */
  for (uint32_t i = 0; i < bufsize / 512; i++)
    if (!MED_WRITE(lba + offset / 512 + i, buffer + i * 512)) return -1;
  return (int32_t)bufsize;
}
int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer, uint16_t bufsize) {
  (void)buffer; (void)bufsize;
  switch (scsi_cmd[0]) {
    case SCSI_SYNC_CACHE_10:
#if FLASH_DRIVE
      MED_FLUSH(); return 0;
#else
      {
        uint32_t before = sd_errors();
        MED_FLUSH();
        if (sd_errors() != before) {
          tud_msc_set_sense(lun, SCSI_SENSE_MEDIUM_ERROR, 0x0C, 0x00);
          return -1;
        }
        return 0;
      }
#endif
    case SCSI_PREVENT_ALLOW_REMOVAL: return 0; /* Windows sends this; nothing to do */
    default: tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00); return -1;
  }
}