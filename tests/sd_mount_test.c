/* Host test for fs_attach(DEV_SD) on odd card layouts: usage  sd_mount_test <sd.img>
 * Prints ATTACH|0/1, WHY|<reason shown on the Sprig screen> and NFILES|<root entries>. */
#include "fs.h"
#include "flashdisk.h"
#include "mock_disk.h"
#include <stdio.h>
int main(int argc, char **argv) {
  if (argc < 2 || !mock_sd_load(argv[1])) return 2;
  int at = fs_attach(DEV_SD);
  FsEntry l[16]; int n = at ? fs_list(0, l, 16) : 0;
  printf("ATTACH|%d\nWHY|%s\nNFILES|%d\n", at, fs_why(), n);
  return 0;
}
