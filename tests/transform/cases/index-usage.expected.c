#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <stdio.h>
#include <string.h>

// A constant loop bound grows the storage; the unrelated integer is not clamped.
int sum64(int *a, int scale) {
  int s = 0;
  for (int i = 0; i < 64; i++) s += a[i];
  return s * scale;
}

// A constant index past the default grows the storage.
int last(int *a) { return a[99]; }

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

// Raising a bounding integer drops its link, so it is left unclamped.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// Moving a pointer drops its links: a[n] no longer measures from the storage main passes.
int moved(int *a, int n) {
  a += 2;
  return a[n];
}

// Shifting, masking or a remainder never raises a non-negative integer, so the link stays.
int shifted(int *a, int n) {
  n >>= 1;
  n &= 0xff;
  return a[n];
}

// Indices still link beside uses the analysis ignores.
int partial(int *a, int n) {
  int *b = a + 1;
  return a[n] + b[0];
}

// An index the analysis can't bound links nothing, so n is left unclamped.
int scaled(int *a, int n) { return a[n * 2]; }

// An integer indexing a local array is clamped to its length, alongside the pointer it indexes.
int local(int *a, int i, int j) {
  int buf[4] = {0};
  return buf[i] + a[j];
}

int table[10];

// A global array bounds its index, through a loop limit too.
int global(int *a, int n) {
  int s = a[0];
  for (int i = 0; i < n; i++) s += table[i];
  return s;
}

struct Rec {
  int vals[3];
};

// A field array bounds its index; each dimension of a 2-D array bounds its own.
int field(struct Rec *r, int i, int g[2][5], int x, int y) { return r->vals[i] + g[x][y]; }

// A library length into a local buffer bounds it.
void into(char *src, int n) {
  char buf[16];
  memcpy(buf, src, n);
}

// An index into storage of unknown size bounds nothing.
int *cursor;
int unknown(int *a, int n) { return a[0] + cursor[n]; }

// sizeof is not evaluated, so its index bounds nothing.
unsigned long measure(int *a, int n) { return sizeof(a[n]); }

// Only a size_t argument is a length: memset's fill byte is a value and stays unclamped.
void fill(char *p, int c, int n) { memset(p, c, n); }

// A value printed into a buffer bounds nothing, and a literal format string is not a buffer.
void print(char *out, int v, unsigned long n) {
  char buf[8];
  snprintf(buf, sizeof buf, "%d", v);
  snprintf(out, n, "%s", buf);
}

// An offset past the array leaves no value in bounds, so the overflow is left for the verifier.
int past(int *a, int n) {
  char buf[4] = {0};
  return buf[n + 10] + a[0];
}

// An integer indexing a local array is clamped with no pointer param beside it.
int alone(int n) {
  char buf[16] = {0};
  return buf[n];
}

// A library length past the default grows the storage it touches.
void padded(char *dst, const char *src, unsigned long n) { memcpy(dst, src, n + 20); }

// A step past 1 can skip a != limit, so it bounds nothing.
int strided(int *a, int n) {
  int s = 0;
  for (int i = 0; i != n; i += 2) s += a[i];
  return s;
}

// n + 1 is indexed, so n stays one below the storage size; the looser loop limit folds away.
int twice(int *a, int n) {
  int s = a[n + 1];
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}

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
    if (__h3 < 0 || __h3 >= __HAVOC_ARRAY_ELEMS) abort();
    inclusive(__h2, __h3);
  }
  {
    char __h4[__HAVOC_STR_MAX];
    char __h5[__HAVOC_STR_MAX];
    unsigned long __h6 = __VERIFIER_nondet_ulong();
    if (__h6 >= (__HAVOC_STR_MAX + 1)) abort();
    copy(__havoc_cstring_fill(__h4, __HAVOC_STR_MAX), __havoc_cstring_fill(__h5, __HAVOC_STR_MAX), __h6);
  }
  {
    int __h7[4];
    for (int __i0 = 0; __i0 < 4; ++__i0)
      __h7[__i0] = __VERIFIER_nondet_int();
    int __h8[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h8[__i0] = __VERIFIER_nondet_int();
    int __h9 = __VERIFIER_nondet_int();
    if (__h9 < 0 || __h9 >= 4) abort();
    int __h10 = __VERIFIER_nondet_int();
    if (__h10 < 0 || __h10 >= __HAVOC_ARRAY_ELEMS) abort();
    pair(__h7, __h8, __h9, __h10);
  }
  {
    int __h11[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h11[__i0] = __VERIFIER_nondet_int();
    raised(__h11, __VERIFIER_nondet_int());
  }
  {
    int __h12[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h12[__i0] = __VERIFIER_nondet_int();
    moved(__h12, __VERIFIER_nondet_int());
  }
  {
    int __h13[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h13[__i0] = __VERIFIER_nondet_int();
    int __h14 = __VERIFIER_nondet_int();
    if (__h14 < 0 || __h14 >= __HAVOC_ARRAY_ELEMS) abort();
    shifted(__h13, __h14);
  }
  {
    int __h15[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h15[__i0] = __VERIFIER_nondet_int();
    int __h16 = __VERIFIER_nondet_int();
    if (__h16 < 0 || __h16 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h15, __h16);
  }
  {
    int __h17[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h17[__i0] = __VERIFIER_nondet_int();
    scaled(__h17, __VERIFIER_nondet_int());
  }
  {
    int __h18[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h18[__i0] = __VERIFIER_nondet_int();
    int __h19 = __VERIFIER_nondet_int();
    if (__h19 < 0 || __h19 >= 4) abort();
    int __h20 = __VERIFIER_nondet_int();
    if (__h20 < 0 || __h20 >= __HAVOC_ARRAY_ELEMS) abort();
    local(__h18, __h19, __h20);
  }
  {
    int __h21[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h21[__i0] = __VERIFIER_nondet_int();
    int __h22 = __VERIFIER_nondet_int();
    if (__h22 < 0 || __h22 >= 11) abort();
    global(__h21, __h22);
  }
  {
    struct Rec __h23[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 3; ++__i1)
        __h23[__i0].vals[__i1] = __VERIFIER_nondet_int();
    int __h24 = __VERIFIER_nondet_int();
    if (__h24 < 0 || __h24 >= 3) abort();
    int __h25[2][5];
    __VERIFIER_nondet_memory(__h25, sizeof(__h25));
    int __h26 = __VERIFIER_nondet_int();
    if (__h26 < 0 || __h26 >= 2) abort();
    int __h27 = __VERIFIER_nondet_int();
    if (__h27 < 0 || __h27 >= 5) abort();
    field(__h23, __h24, __h25, __h26, __h27);
  }
  {
    char __h28[__HAVOC_STR_MAX];
    int __h29 = __VERIFIER_nondet_int();
    if (__h29 < 0 || __h29 >= 17 || __h29 >= (__HAVOC_STR_MAX + 1)) abort();
    into(__havoc_cstring_fill(__h28, __HAVOC_STR_MAX), __h29);
  }
  {
    int __h30[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h30[__i0] = __VERIFIER_nondet_int();
    unknown(__h30, __VERIFIER_nondet_int());
  }
  {
    int __h31[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h31[__i0] = __VERIFIER_nondet_int();
    measure(__h31, __VERIFIER_nondet_int());
  }
  {
    char __h32[__HAVOC_STR_MAX];
    int __h33 = __VERIFIER_nondet_int();
    if (__h33 < 0 || __h33 >= (__HAVOC_STR_MAX + 1)) abort();
    fill(__havoc_cstring_fill(__h32, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __h33);
  }
  {
    char __h34[__HAVOC_STR_MAX];
    unsigned long __h35 = __VERIFIER_nondet_ulong();
    if (__h35 >= (__HAVOC_STR_MAX + 1)) abort();
    print(__havoc_cstring_fill(__h34, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __h35);
  }
  {
    int __h36[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h36[__i0] = __VERIFIER_nondet_int();
    past(__h36, __VERIFIER_nondet_int());
  }
  {
    int __h37 = __VERIFIER_nondet_int();
    if (__h37 < 0 || __h37 >= 16) abort();
    alone(__h37);
  }
  {
    char __h38[21];
    char __h39[21];
    unsigned long __h40 = __VERIFIER_nondet_ulong();
    if (__h40 >= 2) abort();
    padded(__havoc_cstring_fill(__h38, 21), __havoc_cstring_fill(__h39, 21), __h40);
  }
  {
    int __h41[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h41[__i0] = __VERIFIER_nondet_int();
    strided(__h41, __VERIFIER_nondet_int());
  }
  {
    int __h42[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h42[__i0] = __VERIFIER_nondet_int();
    int __h43 = __VERIFIER_nondet_int();
    if (__h43 < 0 || __h43 >= (__HAVOC_ARRAY_ELEMS - 1)) abort();
    twice(__h42, __h43);
  }
  if (0) reach_error();
  return 0;
}
