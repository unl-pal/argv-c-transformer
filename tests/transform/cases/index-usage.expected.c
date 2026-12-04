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

// Counting down from n - 1 reaches index n - 1.
int down(int *a, int n) {
  int s = 0;
  for (int i = n - 1; i >= 0; i--) s += a[i];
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

// A file-scope integer nothing writes is a constant.
static int SIZE = 12;

// The inner limit subtracts the outer loop variable at its smallest.
void bubble(int *a) {
  for (int i = 0; i < SIZE - 1; i++)
    for (int j = 0; j < SIZE - i - 1; j++)
      if (a[j] > a[j + 1]) {
        int t = a[j];
        a[j] = a[j + 1];
        a[j + 1] = t;
      }
}

// A local is bounded by every value assigned to it; decrements only lower it.
void insertion(int *a) {
  for (int i = 0; i < SIZE; i++) {
    int val = a[i];
    int j = i - 1;
    while (j >= 0 && a[j] > val) {
      a[j + 1] = a[j];
      j--;
    }
    a[j + 1] = val;
  }
}

// Each assignment is bounded where it happens.
int smallest(int *a) {
  int min = 0;
  for (int j = 1; j < SIZE; j++)
    if (a[j] < a[min]) min = j;
  return min;
}

// x % SIZE stays below SIZE.
int pick(int *a, int x) { return a[x % SIZE]; }

static int written = 4;
void grow(void) { written++; }

// A global something writes is not a constant.
int read_written(int *a) {
  int s = 0;
  for (int i = 0; i < written; i++) s += a[i];
  return s;
}

// Indices still link when other uses can't be followed; k reaches nothing and is left alone.
int partial(int *a, int n, int k) {
  int *b = a + 1;
  return a[n] + b[0] + k;
}

// An integer in an index the analysis can't bound is clamped to the smallest storage.
int scaled(int *a, int n, int k) { return a[n * 2] + k; }

// A local that only ever copies the pointer is followed as the pointer.
int alias_sum(int *a, int n) {
  int *p;
  p = a;
  int *q = p;
  int s = 0;
  for (int i = 0; i < n; i++) s += q[i];
  return s;
}

// A pointer passed to a call Clang couldn't resolve is treated as a library call.
int unresolved(char *s, int n) { return measure(s, n, UNDEFINED_FLAG); }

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
    int __h6[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h6[__i0] = __VERIFIER_nondet_int();
    int __h7 = __VERIFIER_nondet_int();
    if (__h7 < 0 || __h7 >= (__HAVOC_ARRAY_ELEMS + 1)) abort();
    down(__h6, __h7);
  }
  {
    char __h8[__HAVOC_STR_MAX];
    char __h9[__HAVOC_STR_MAX];
    unsigned long __h10 = __VERIFIER_nondet_ulong();
    if (__h10 >= (__HAVOC_STR_MAX + 1)) abort();
    copy(__havoc_cstring_fill(__h8, __HAVOC_STR_MAX), __havoc_cstring_fill(__h9, __HAVOC_STR_MAX), __h10);
  }
  {
    int __h11[4];
    for (int __i0 = 0; __i0 < 4; ++__i0)
      __h11[__i0] = __VERIFIER_nondet_int();
    int __h12[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h12[__i0] = __VERIFIER_nondet_int();
    int __h13 = __VERIFIER_nondet_int();
    if (__h13 < 0 || __h13 >= 4) abort();
    int __h14 = __VERIFIER_nondet_int();
    if (__h14 < 0 || __h14 >= __HAVOC_ARRAY_ELEMS) abort();
    pair(__h11, __h12, __h13, __h14);
  }
  {
    int __h15[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h15[__i0] = __VERIFIER_nondet_int();
    int __h16 = __VERIFIER_nondet_int();
    if (__h16 < 0 || __h16 >= __HAVOC_ARRAY_ELEMS) abort();
    walk(__h15, __h16, __VERIFIER_nondet_int());
  }
  {
    int __h17[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h17[__i0] = __VERIFIER_nondet_int();
    int __h18 = __VERIFIER_nondet_int();
    if (__h18 < 0 || __h18 >= __HAVOC_ARRAY_ELEMS) abort();
    raised(__h17, __h18);
  }
  {
    int __h19[12];
    for (int __i0 = 0; __i0 < 12; ++__i0)
      __h19[__i0] = __VERIFIER_nondet_int();
    bubble(__h19);
  }
  {
    int __h20[12];
    for (int __i0 = 0; __i0 < 12; ++__i0)
      __h20[__i0] = __VERIFIER_nondet_int();
    insertion(__h20);
  }
  {
    int __h21[12];
    for (int __i0 = 0; __i0 < 12; ++__i0)
      __h21[__i0] = __VERIFIER_nondet_int();
    smallest(__h21);
  }
  {
    int __h22[12];
    for (int __i0 = 0; __i0 < 12; ++__i0)
      __h22[__i0] = __VERIFIER_nondet_int();
    pick(__h22, __VERIFIER_nondet_int());
  }
  {
    grow();
  }
  {
    int __h23[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h23[__i0] = __VERIFIER_nondet_int();
    read_written(__h23);
  }
  {
    int __h24[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h24[__i0] = __VERIFIER_nondet_int();
    int __h25 = __VERIFIER_nondet_int();
    if (__h25 < 0 || __h25 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h24, __h25, __VERIFIER_nondet_int());
  }
  {
    int __h26[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h26[__i0] = __VERIFIER_nondet_int();
    int __h27 = __VERIFIER_nondet_int();
    if (__h27 < 0 || __h27 >= __HAVOC_ARRAY_ELEMS) abort();
    scaled(__h26, __h27, __VERIFIER_nondet_int());
  }
  {
    int __h28[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h28[__i0] = __VERIFIER_nondet_int();
    int __h29 = __VERIFIER_nondet_int();
    if (__h29 < 0 || __h29 >= (__HAVOC_ARRAY_ELEMS + 1)) abort();
    alias_sum(__h28, __h29);
  }
  {
    char __h30[__HAVOC_STR_MAX];
    int __h31 = __VERIFIER_nondet_int();
    if (__h31 < 0 || __h31 >= (__HAVOC_STR_MAX + 1)) abort();
    unresolved(__havoc_cstring_fill(__h30, __HAVOC_STR_MAX), __h31);
  }
  if (0) reach_error();
  return 0;
}
