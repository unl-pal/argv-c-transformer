#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

int helper(int x) { return x; }

// With log_t unknown, `log_t *log;` makes Sema implicitly declare the library
// function log() at that spot. That declaration has no text of its own, so
// the body must come through intact.
int f(int x) {
  log_t *log;
  return __VERIFIER_nondet_int();
}

int main(void) {
  {
    helper(__VERIFIER_nondet_int());
  }
  {
    f(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
