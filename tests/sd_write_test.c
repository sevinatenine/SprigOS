/* Host test for fs_write_file on an SD (MBR + FAT32) image.  sd_write_test <in.img> <out.img> */
#include "fs.h"
#include "mock_disk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint32_t sum(const uint8_t *p, uint32_t n) { uint32_t h = 0; while (n--) h = h * 31 + *p++; return h; }
int main(int argc, char **argv) {
  if (argc < 3 || !mock_sd_load(argv[1])) return 2;
  printf("ATTACH|%d\n", fs_attach(DEV_SD));
  FsEntry before[8]; int nb = fs_list(0, before, 8);
  static uint8_t a[70000], b[1500], got[70000];
  for (uint32_t i = 0; i < sizeof a; i++) a[i] = (uint8_t)(i * 7 + (i >> 8));
  for (uint32_t i = 0; i < sizeof b; i++) b[i] = (uint8_t)(255 - i);
  printf("W1|%d\n", fs_write_file(0, "GAME12.SAV", a, sizeof a));
  FsEntry e; printf("F1|%d|%u\n", fs_find(0, "GAME12.SAV", &e), (unsigned)e.size);
  uint32_t n = fs_read(&e, 0, got, sizeof got); printf("R1|%u|%d\n", (unsigned)n, sum(got, n) == sum(a, sizeof a));
  FsEntry g; uint32_t fr0 = fs_free_kb();
  printf("W2|%d\n", fs_write_file(0, "game12.sav", b, sizeof b)); /* replace, smaller, lower-case */
  printf("F2|%d|%u\n", fs_find(0, "GAME12.SAV", &e), (unsigned)e.size);
  n = fs_read(&e, 0, got, sizeof got); printf("R2|%u|%d\n", (unsigned)n, sum(got, n) == sum(b, sizeof b));
  printf("W3|%d\n", fs_write_file(0, "BAD NAME.SAV", b, 10));  /* refused */
  printf("W4|%d\n", fs_write_file(0, "EMPTY.SS0", b, 0));
  printf("F4|%d|%u\n", fs_find(0, "EMPTY.SS0", &e), (unsigned)e.size);
  if (fs_find(0, "Games", &g)) { printf("W5|%d\n", fs_write_file(g.cluster, "SUBF.SAV", a, 20000)); /* inside a sub-folder */
    printf("F5|%d\n", fs_find(g.cluster, "SUBF.SAV", &e)); n = fs_read(&e, 0, got, sizeof got); printf("R5|%u|%d\n", (unsigned)n, sum(got, n) == sum(a, 20000)); }
  /* the old files must be untouched */
  FsEntry big; fs_find(0, "Big Track.smf", &big); printf("BIG|%u\n", (unsigned)big.size);
  printf("FREE|%u|%u\n", (unsigned)fr0, (unsigned)fs_free_kb());
  printf("NB|%d|%d\n", nb, fs_list(0, before, 8));
  mock_sd_save(argv[2]);
  return 0;
}
