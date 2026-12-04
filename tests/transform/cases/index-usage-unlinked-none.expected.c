#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

// Under clampUnlinked=none.
int walk(int *a, int n, int k) {
  int s = 0;
  while (n-- > 0) s += *a++;
  return s + k;
}

int scaled(int *a, int n, int k) { return a[n * 2] + k; }

int partial(int *a, int n, int k) {
  int *b = a + 1;
  return a[n] + b[0] + k;
}

int main(void) {
  {
    int __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0] = __VERIFIER_nondet_int();
    walk(__h0, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h1[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0] = __VERIFIER_nondet_int();
    scaled(__h1, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h2[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h2[__i0] = __VERIFIER_nondet_int();
    int __h3 = __VERIFIER_nondet_int();
    if (__h3 < 0 || __h3 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h2, __h3, __VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
