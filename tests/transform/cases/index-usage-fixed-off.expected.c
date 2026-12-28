#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

// Under clampFixedArrays=false: only the pointer index is clamped.
int local(int *a, int i, int j) {
  int buf[4] = {0};
  return buf[i] + a[j];
}

int main(void) {
  {
    int __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0] = __VERIFIER_nondet_int();
    int __h1 = __VERIFIER_nondet_int();
    if (__h1 < 0 || __h1 >= __HAVOC_ARRAY_ELEMS) abort();
    local(__h0, __VERIFIER_nondet_int(), __h1);
  }
  if (0) reach_error();
  return 0;
}
