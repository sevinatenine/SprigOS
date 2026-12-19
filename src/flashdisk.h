/* Flash-backed block device (512-byte sectors). OFF by default now that the SD card is the drive:
 * with FLASH_DRIVE 0 the whole 2 MB flash belongs to the firmware (apart from one 4 KB settings sector at the very
 * top) and the USB port shows the SD card. Set FLASH_DRIVE 1 to get the old 1.25 MB FAT12 Sprig drive back. */
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "pico.h"

#ifndef FLASH_DRIVE
#define FLASH_DRIVE 0
#endif

#if FLASH_DRIVE
#define FS_OFFSET 0x0C0000u                      /* flash offset where the drive starts */
#define SETTINGS_OFFSET (FS_OFFSET - 4096u)      /* one 4 KB sector for saved settings; firmware must stay below this (764 KB) */
#define FS_SIZE (PICO_FLASH_SIZE_BYTES - FS_OFFSET)
#else
#define SETTINGS_OFFSET (PICO_FLASH_SIZE_BYTES - 4096u) /* last sector of flash: everything below it is firmware */
#define FS_OFFSET PICO_FLASH_SIZE_BYTES
#define FS_SIZE 0u
#endif
#define FS_SECTORS (FS_SIZE / 512u)

bool disk_init(void);                         /* false if the firmware is too big (or the flash drive is off) */
bool disk_ok(void);
void disk_read(uint32_t lba, uint8_t *dst);   /* copy one 512-byte sector (sees unflushed writes) */
const uint8_t *disk_view(uint32_t lba);       /* read-only pointer to one sector; valid until the next write */
bool disk_write(uint32_t lba, const uint8_t *src); /* goes to a write-back cache; flushed to flash later */
void disk_flush(void);                        /* force all cached writes into flash now */
void disk_poll(void);                         /* call often: flushes after ~300 ms without writes */
uint32_t disk_gen(void);                      /* increments on every write (apps use it to know when to rescan) */
const uint8_t *disk_flash_ptr(uint32_t lba);  /* XIP address of a sector: only valid after disk_flush() */
