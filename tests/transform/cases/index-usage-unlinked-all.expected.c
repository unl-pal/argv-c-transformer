#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

// Under clampUnlinked=all.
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
    int __h1 = __VERIFIER_nondet_int();
    if (__h1 < 0 || __h1 >= __HAVOC_ARRAY_ELEMS) abort();
    int __h2 = __VERIFIER_nondet_int();
    if (__h2 < 0 || __h2 >= __HAVOC_ARRAY_ELEMS) abort();
    walk(__h0, __h1, __h2);
  }
  {
    int __h3[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h3[__i0] = __VERIFIER_nondet_int();
    int __h4 = __VERIFIER_nondet_int();
    if (__h4 < 0 || __h4 >= __HAVOC_ARRAY_ELEMS) abort();
    int __h5 = __VERIFIER_nondet_int();
    if (__h5 < 0 || __h5 >= __HAVOC_ARRAY_ELEMS) abort();
    scaled(__h3, __h4, __h5);
  }
  {
    int __h6[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h6[__i0] = __VERIFIER_nondet_int();
    int __h7 = __VERIFIER_nondet_int();
    if (__h7 < 0 || __h7 >= __HAVOC_ARRAY_ELEMS) abort();
    int __h8 = __VERIFIER_nondet_int();
    if (__h8 < 0 || __h8 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h6, __h7, __h8);
  }
  if (0) reach_error();
  return 0;
}
