/* microSD card in SPI mode (shares SPI0 with the display). Block device with a small write-back cache.
 * Everything runs on core 0 only. */
#pragma once
#include <stdint.h>
#include <stdbool.h>

bool sd_init(void);                              /* (re)initialise the card; false if none / unsupported */
bool sd_present(void);
uint32_t sd_sectors(void);                       /* 512-byte sectors */
const uint8_t *sd_view(uint32_t lba);            /* read-only; valid until ~6 other sectors are touched */
bool sd_write(uint32_t lba, const uint8_t *src); /* write-back cached */
bool sd_flush(void);
void sd_poll(void);                              /* call often: flushes ~300 ms after the last write */
uint32_t sd_errors(void);                        /* blocks that could not be read since the last sd_init() (0 = bus is healthy) */
uint32_t sd_gen(void);                           /* bumps on init and on every write */
