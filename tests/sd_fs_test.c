/* Host test for FAT32 + MBR on the SD path of src/fs.c: usage  sd_fs_test <sd.img> <out.img> */
#include "fs.h"
#include "flashdisk.h"
#include "mock_disk.h"
#include <stdio.h>
#include <string.h>

static void walk(uint32_t dir, const char *prefix) {
  FsEntry l[64]; int n = fs_list(dir, l, 64);
  for (int i = 0; i < n; i++) {
    char p[300]; snprintf(p, sizeof p, "%.100s/%.100s", prefix, l[i].name);
    printf("E|%s|%u|%d|dev=%d\n", p, (unsigned)l[i].size, l[i].dir, l[i].dev);
    if (l[i].dir) { walk(l[i].cluster, p); continue; }
    uint32_t sum = 0, off = 0, got; uint8_t b[300];  /* odd read size on purpose; also exercises the read cursor */
    while ((got = fs_read(&l[i], off, b, sizeof b)) > 0) { for (uint32_t k = 0; k < got; k++) sum = sum * 31 + b[k]; off += got; }
    printf("S|%s|%u|%u|mapped=%d\n", p, (unsigned)off, (unsigned)sum, fs_map(&l[i]) != NULL);
    uint8_t one[7]; uint32_t mid = l[i].size / 2; /* random access read */
    uint32_t g = fs_read(&l[i], mid, one, sizeof one); uint32_t s2 = 0; for (uint32_t k = 0; k < g; k++) s2 = s2 * 31 + one[k];
    printf("R|%s|%u|%u\n", p, (unsigned)mid, (unsigned)s2);
  }
}
int main(int argc, char **argv) {
  if (argc < 3 || !mock_sd_load(argv[1])) return 2;
  int at = fs_attach(DEV_SD), rd = fs_ready(), dk = fs_dev_ok(); /* sequenced: printf argument order is unspecified */
  printf("ATTACH|%d\nREADY|%d\nDEVOK|%d\n", at, rd, dk);
  printf("FREE|%u\n", (unsigned)fs_free_kb());
  walk(0, "");
  FsEntry e;
  printf("FIND|%d\n", fs_find(0, "big track.smf", &e));
  if (fs_find(0, "big track.smf", &e)) { printf("DEL|%d\n", fs_delete(&e)); }
  printf("FREE_AFTER|%u\n", (unsigned)fs_free_kb());
  printf("FIND_AFTER|%d\n", fs_find(0, "big track.smf", &e));
  mock_sd_save(argv[2]);
  return 0;
}
