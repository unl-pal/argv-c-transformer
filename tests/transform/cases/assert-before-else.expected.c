#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <assert.h>

int g;

void check(int a, int b) {
  if (a > 0)
    ((b > 0) ? (void)0 : reach_error());
  else
    g = 1;
  g += (((a != b) ? (void)0 : reach_error()), a);
}

int main(void) {
  {
    check(__VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
