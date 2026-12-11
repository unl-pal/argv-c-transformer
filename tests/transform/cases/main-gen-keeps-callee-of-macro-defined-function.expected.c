#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"



/* Collapses to no-ops, so it is discarded and its body stripped. */
static void notify(int v) ;

/* The call spells its callee through a macro argument, so it can't be
 * havocked: `run` is discarded with its body intact, still calling `notify`,
 * whose declaration must therefore stay. */
#define GEN(name, cb) static void name(int v) { cb(v); }
GEN(run, notify)

int keep(int n) { return n + 1; }

int main(void) {
  {
    keep(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
