/* Small FAT12/16/32 driver for the flash drive and the SD card: lists directories (with long names), maps contiguous
 * files straight into XIP flash, reads/deletes files, and can quick-format an empty volume. */
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum { DEV_FLASH, DEV_SD };

typedef struct {
  char name[32];            /* long name if present (truncated to 31), else 8.3 */
  char ext[4];              /* 8.3 extension, upper case ("SMF") */
  uint32_t cluster, size;
  uint32_t idx, parent;     /* position inside its directory (for delete) */
  uint8_t nlfn;
  bool dir;
  uint8_t dev;              /* DEV_FLASH / DEV_SD: where this entry lives */
} FsEntry;

void fs_use(int dev);  /* select which volume the calls below act on (entry-taking calls follow e->dev) */
int fs_dev(void);
bool fs_attach(int dev); /* select + (re)mount; DEV_SD re-initialises the card first */
bool fs_dev_ok(void);    /* the selected device exists (flash enabled / SD card answered) */
uint32_t fs_gen(void);   /* changes whenever the selected device is written */
const char *fs_why(void); /* after a failed mount: short reason for the screen, e.g. "EXFAT: USE FAT32" */
bool fs_mount(void);   /* parse the boot sector; false if there is no usable volume */
bool fs_mkfs(void);    /* quick-format the whole flash drive as FAT12, then mount it */
bool fs_ready(void);   /* also re-reads the volume if the computer changed it */
bool fs_blank(void);   /* no boot signature: nothing worth keeping, OK to auto-format */
int fs_list(uint32_t dir, FsEntry *out, int max);       /* dir 0 = root; hides dot-files/hidden/system */
bool fs_find(uint32_t dir, const char *name, FsEntry *out); /* case-insensitive */
bool fs_ext(const FsEntry *e, const char *ext);         /* fs_ext(e, "SMF") */
const uint8_t *fs_map(const FsEntry *e);                /* XIP pointer if a flash-drive file is contiguous, else NULL (always NULL on SD) */
uint32_t fs_read(const FsEntry *e, uint32_t off, void *buf, uint32_t len);
uint32_t fs_free_kb(void);   /* 0xFFFFFFFF if unknown */
bool fs_delete(const FsEntry *e);                       /* files and empty directories only */
bool fs_write_file(uint32_t dir, const char *name83, const void *data, uint32_t len); /* create/replace NAME.EXT in dir (0 = root) on the selected volume */

/* app glue (app_media.c / app_js.c) */
void media_play_file(const uint8_t *smf);   /* flash: played in place */
void media_play_sd(const FsEntry *e);        /* SD: streamed (audio ring buffer + per-frame reads) */
int js_run_file(const FsEntry *e);
const char *gb_run_file(const FsEntry *e);  /* Game Boy ROM (app_gb.c): NULL = played, else a message for the screen */