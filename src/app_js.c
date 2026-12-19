/* Sprig games: runs a Sprig JS game (.js file on the Sprig drive). The list/picker is the shared
 * browser in app_files.c; this file just loads the source into RAM and hands it to the JS engine.
 *
 * Running the JS needs a JavaScript engine + the Sprig engine bindings (setMap, addSprite,
 * onInput, playTune, ...). That's the JerryScript glue from Hack Club's sprig firmware repo;
 * implement sprig_js_run() there. Until then this weak stub reports that it isn't linked. */
#include "sprig.h"
#include "fs.h"
#include <stdlib.h>

__attribute__((weak)) int sprig_js_run(const char *src, uint32_t len) {
  (void)src; (void)len;
  return -1; /* engine not linked */
}

/* returns <0 on failure: -1 engine not linked, -2 file empty/too big, -3 out of memory */
int js_run_file(const FsEntry *e) {
  if (!e->size || e->size > 32 * 1024) return -2;
  char *src = malloc(e->size + 1);
  if (!src) return -3;
  uint32_t n = fs_read(e, 0, src, e->size);
  src[n] = 0;
  int r = sprig_js_run(src, n);
  free(src);
  return r;
}
