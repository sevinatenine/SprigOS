/* Host test for src/fs.c: usage  fs_test <image> <out_after_delete> </path_to_delete> <out_mkfs> */
#include "fs.h"
#include "flashdisk.h"
#include "mock_disk.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void walk(uint32_t dir, const char *prefix) {
  FsEntry local[64];
  int n = fs_list(dir, local, 64);
  for (int i = 0; i < n; i++) {
    char path[400]; snprintf(path, sizeof path, "%.150s/%.100s", prefix, local[i].name);
    printf("E|%s|%s|%u|%d\n", path, local[i].ext, (unsigned)local[i].size, local[i].dir);
    if (local[i].dir) { walk(local[i].cluster, path); continue; }
    uint32_t sum = 0, off = 0, got; uint8_t buf[37];
    while ((got = fs_read(&local[i], off, buf, sizeof buf)) > 0) { for (uint32_t k = 0; k < got; k++) sum = sum * 31 + buf[k]; off += got; }
    const uint8_t *m = fs_map(&local[i]);
    int same = -1;
    if (m) { same = 1; uint32_t s2 = 0; for (uint32_t k = 0; k < local[i].size; k++) s2 = s2 * 31 + m[k]; if (s2 != sum) same = 0; }
    printf("S|%s|%u|%u|mapped=%d|mapmatch=%d\n", path, (unsigned)off, (unsigned)sum, m != NULL, same);
  }
}

int main(int argc, char **argv) {
  if (argc < 5) return 2;
  if (!mock_load(argv[1])) { puts("load failed"); return 1; }
  printf("MOUNT|%d\n", fs_mount());
  printf("READY|%d\n", fs_ready());
  printf("FREE|%u\n", (unsigned)(fs_free_kb() * 1024u));
  walk(0, "");
  FsEntry e;
  printf("FIND|%d\n", fs_find(0, "my long video name.SMF", &e));
  printf("FINDNO|%d\n", fs_find(0, "nothere.smf", &e));
  char dirn[64] = "", name[96];
  const char *p = argv[3] + 1, *sl = strchr(p, '/');
  uint32_t dir = 0;
  if (sl) { snprintf(dirn, sizeof dirn, "%.*s", (int)(sl - p), p); snprintf(name, sizeof name, "%s", sl + 1); if (fs_find(0, dirn, &e)) dir = e.cluster; }
  else snprintf(name, sizeof name, "%s", p);
  bool found = fs_find(dir, name, &e);
  printf("DELFIND|%d\n", found);
  if (found) printf("DELETE|%d\n", fs_delete(&e));
  printf("FREE_AFTER|%u\n", (unsigned)(fs_free_kb() * 1024u));
  printf("FIND_AFTER|%d\n", fs_find(dir, name, &e));
  if (fs_find(0, "Music", &e)) printf("DELDIR_NONEMPTY|%d\n", fs_delete(&e));
  mock_save(argv[2]);
  mock_erase();
  printf("BLANK|%d\n", fs_blank());
  printf("MOUNT_BLANK|%d\n", fs_mount());
  printf("READY_BLANK|%d\n", fs_ready());
  printf("MKFS|%d\n", fs_mkfs());
  printf("MKFS_FREE|%u\n", (unsigned)(fs_free_kb() * 1024u));
  FsEntry t[4];
  printf("MKFS_LIST|%d\n", fs_list(0, t, 4));
  mock_save(argv[4]);
  return 0;
}
