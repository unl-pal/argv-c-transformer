#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

/* An unsigned constant past INT64_MAX is no usable index bound; it is skipped, not converted. */
int last(int *p) { return p[0xFFFFFFFFFFFFFFFFUL]; }
int mask(unsigned long *p, int n) { return p[n] == 0xFFFFFFFFFFFFFFFFUL; }

int main(void) {
  {
    int __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0] = __VERIFIER_nondet_int();
    last(__h0);
  }
  {
    unsigned long __h1[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0] = __VERIFIER_nondet_ulong();
    int __h2 = __VERIFIER_nondet_int();
    if (__h2 < 0 || __h2 >= __HAVOC_ARRAY_ELEMS) abort();
    mask(__h1, __h2);
  }
  if (0) reach_error();
  return 0;
}
