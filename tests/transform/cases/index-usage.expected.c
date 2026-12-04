#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <string.h>

// A constant loop bound sizes the storage exactly; the unrelated integer is not clamped.
int sum64(int *a, int scale) {
  int s = 0;
  for (int i = 0; i < 64; i++) s += a[i];
  return s * scale;
}

// A constant index past the default grows the storage.
int last(int *a) { return a[99]; }

// n + 1 is indexed, so n stays one below the storage size.
int next(int *a, int n) { return a[n + 1]; }

// An inclusive bound indexes n itself.
int inclusive(int *a, int n) {
  int s = 0;
  for (int i = 0; i <= n; i++) s += a[i];
  return s;
}

// A library length bounds the bytes it touches in both buffers.
void copy(char *dst, const char *src, unsigned long n) { memcpy(dst, src, n); }

// Each integer is clamped against the pointer it indexes.
int pair(int a[4], int *b, int i, int j) { return a[i] + b[j]; }

// Stepping the pointer can't be followed; n controls the loop that uses it, so only n is clamped.
int walk(int *a, int n, int k) {
  int s = 0;
  while (n-- > 0) s += *a++;
  return s + k;
}

// Raising a bounding integer drops its link, but it still reaches the index.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// Indices still link when other uses can't be followed; k reaches nothing and is left alone.
int partial(int *a, int n, int k) {
  int *b = a + 1;
  return a[n] + b[0] + k;
}

// An integer in an index the analysis can't bound is clamped to the smallest storage.
int scaled(int *a, int n, int k) { return a[n * 2] + k; }

int main(void) {
  {
    int __h0[64];
    for (int __i0 = 0; __i0 < 64; ++__i0)
      __h0[__i0] = __VERIFIER_nondet_int();
    sum64(__h0, __VERIFIER_nondet_int());
  }
  {
    int __h1[100];
    for (int __i0 = 0; __i0 < 100; ++__i0)
      __h1[__i0] = __VERIFIER_nondet_int();
    last(__h1);
  }
  {
    int __h2[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h2[__i0] = __VERIFIER_nondet_int();
    int __h3 = __VERIFIER_nondet_int();
    if (__h3 < 0 || __h3 >= (__HAVOC_ARRAY_ELEMS - 1)) abort();
    next(__h2, __h3);
  }
  {
    int __h4[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h4[__i0] = __VERIFIER_nondet_int();
    int __h5 = __VERIFIER_nondet_int();
    if (__h5 < 0 || __h5 >= __HAVOC_ARRAY_ELEMS) abort();
    inclusive(__h4, __h5);
  }
  {
    char __h6[__HAVOC_STR_MAX];
    char __h7[__HAVOC_STR_MAX];
    unsigned long __h8 = __VERIFIER_nondet_ulong();
    if (__h8 >= (__HAVOC_STR_MAX + 1)) abort();
    copy(__havoc_cstring_fill(__h6, __HAVOC_STR_MAX), __havoc_cstring_fill(__h7, __HAVOC_STR_MAX), __h8);
  }
  {
    int __h9[4];
    for (int __i0 = 0; __i0 < 4; ++__i0)
      __h9[__i0] = __VERIFIER_nondet_int();
    int __h10[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h10[__i0] = __VERIFIER_nondet_int();
    int __h11 = __VERIFIER_nondet_int();
    if (__h11 < 0 || __h11 >= 4) abort();
    int __h12 = __VERIFIER_nondet_int();
    if (__h12 < 0 || __h12 >= __HAVOC_ARRAY_ELEMS) abort();
    pair(__h9, __h10, __h11, __h12);
  }
  {
    int __h13[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h13[__i0] = __VERIFIER_nondet_int();
    int __h14 = __VERIFIER_nondet_int();
    if (__h14 < 0 || __h14 >= __HAVOC_ARRAY_ELEMS) abort();
    walk(__h13, __h14, __VERIFIER_nondet_int());
  }
  {
    int __h15[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h15[__i0] = __VERIFIER_nondet_int();
    int __h16 = __VERIFIER_nondet_int();
    if (__h16 < 0 || __h16 >= __HAVOC_ARRAY_ELEMS) abort();
    raised(__h15, __h16);
  }
  {
    int __h17[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h17[__i0] = __VERIFIER_nondet_int();
    int __h18 = __VERIFIER_nondet_int();
    if (__h18 < 0 || __h18 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h17, __h18, __VERIFIER_nondet_int());
  }
  {
    int __h19[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h19[__i0] = __VERIFIER_nondet_int();
    int __h20 = __VERIFIER_nondet_int();
    if (__h20 < 0 || __h20 >= __HAVOC_ARRAY_ELEMS) abort();
    scaled(__h19, __h20, __VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
