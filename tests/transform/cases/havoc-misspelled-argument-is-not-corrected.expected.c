#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

int total;
int keyval(int a) { return a + 1; }

// totl is undeclared: the call is left as written, not havocked as keyval(total).
int f(void) { return keyval(totl); }

int main(void) {
  {
    keyval(__VERIFIER_nondet_int());
  }
  {
    f();
  }
  if (0) reach_error();
  return 0;
}
