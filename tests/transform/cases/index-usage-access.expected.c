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
  for (int i = 0; i <= n; i++) s += a[__HAVOC_GUARD(n < 0 || (i) >= __HAVOC_ARRAY_ELEMS, i)];
  return s;
}

// A library length bounds the bytes it touches in both buffers.
void copy(char *dst, const char *src, unsigned long n) { if ((n) > __HAVOC_STR_MAX) abort(); memcpy(dst, src, n); }

// Each integer is clamped against the pointer it indexes.
int pair(int a[4], int *b, int i, int j) { if (i < 0 || (i) >= 4) abort(); if (j < 0 || (j) >= __HAVOC_ARRAY_ELEMS) abort(); return a[i] + b[j]; }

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
  if (n < 0 || (n) >= __HAVOC_ARRAY_ELEMS) abort();
  return a[n];
}

// Indices still link beside uses the analysis ignores.
int partial(int *a, int n) {
  int *b = a + 1;
  if (n < 0 || (n) >= __HAVOC_ARRAY_ELEMS) abort();
  return a[n] + b[0];
}

// An index the analysis can't bound links nothing, so n is left unclamped.
int scaled(int *a, int n) { return a[n * 2]; }

// An integer indexing a local array is clamped to its length, alongside the pointer it indexes.
int local(int *a, int i, int j) {
  int buf[4] = {0};
  if (i < 0 || (i) >= 4) abort();
  if (j < 0 || (j) >= __HAVOC_ARRAY_ELEMS) abort();
  return buf[i] + a[j];
}

int table[10];

// A global array bounds its index, through a loop limit too.
int global(int *a, int n) {
  int s = a[0];
  for (int i = 0; i < n; i++) s += table[__HAVOC_GUARD(n < 0 || (i) >= 10, i)];
  return s;
}

struct Rec {
  int vals[3];
};

// A field array bounds its index; each dimension of a 2-D array bounds its own.
int field(struct Rec *r, int i, int g[2][5], int x, int y) { if (i < 0 || (i) >= 3) abort(); if (y < 0 || (y) >= 5) abort(); if (x < 0 || (x) >= 2) abort(); return r->vals[i] + g[x][y]; }

// A library length into a local buffer bounds it.
void into(char *src, int n) {
  char buf[16];
  if (n < 0 || (n) > 16) abort();
  if (n < 0 || (n) > __HAVOC_STR_MAX) abort();
  memcpy(buf, src, n);
}

// An index into storage of unknown size bounds nothing.
int *cursor;
int unknown(int *a, int n) { return a[0] + cursor[n]; }

// sizeof is not evaluated, so its index bounds nothing.
unsigned long measure(int *a, int n) { return sizeof(a[n]); }

// Only a size_t argument is a length: memset's fill byte is a value and stays unclamped.
void fill(char *p, int c, int n) { if (n < 0 || (n) > __HAVOC_STR_MAX) abort(); memset(p, c, n); }

// A value printed into a buffer bounds nothing, and a literal format string is not a buffer.
void print(char *out, int v, unsigned long n) {
  char buf[8];
  snprintf(buf, sizeof buf, "%d", v);
  if ((n) > __HAVOC_STR_MAX) abort();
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
  if (n < 0 || (n) >= 16) abort();
  return buf[n];
}

// A library length past the default grows the storage it touches.
void padded(char *dst, const char *src, unsigned long n) { if ((n + 20) > 21) abort(); memcpy(dst, src, n + 20); }

// A step past 1 can skip a != limit, so it bounds nothing.
int strided(int *a, int n) {
  int s = 0;
  for (int i = 0; i != n; i += 2) s += a[i];
  return s;
}

// n + 1 is indexed, so n stays one below the storage size; the looser loop limit folds away.
int twice(int *a, int n) {
  if (n < 0 || (n + 1) >= __HAVOC_ARRAY_ELEMS) abort();
  int s = a[n + 1];
  for (int i = 0; i < n; i++) s += a[__HAVOC_GUARD(n < 0 || (i) >= __HAVOC_ARRAY_ELEMS, i)];
  return s;
}

// A loop condition is evaluated once per iteration, so its access is guarded in place.
int scan(int *a, int n) {
  int i = n;
  while (a[__HAVOC_GUARD(n < 0 || (n) >= __HAVOC_ARRAY_ELEMS, n)] != 0 && i > 0) i--;
  return i;
}

// The right of && runs only when the left holds, so its access is guarded in place.
int gated(int *a, int ok, int n) { return ok && a[__HAVOC_GUARD(n < 0 || (n) >= __HAVOC_ARRAY_ELEMS, n)]; }

// Only the chosen arm of ?: runs; a guard ahead of the statement would prune the other.
int chosen(int *a, int n) { return n < 2 ? a[__HAVOC_GUARD(n < 0 || (n) >= __HAVOC_ARRAY_ELEMS, n)] : 0; }

// An if condition always runs, so its access is guarded ahead of the if.
int tested(int *a, int n) {
  if (n < 0 || (n) >= __HAVOC_ARRAY_ELEMS) abort();
  if (a[n] > 0) return 1;
  return 0;
}

// An unbraced body runs only when its condition holds.
int unbraced(int *a, int c, int n) {
  if (c) return a[__HAVOC_GUARD(n < 0 || (n) >= __HAVOC_ARRAY_ELEMS, n)];
  return 0;
}




// An access inside a havocked call's arguments is erased with the call, so it gets no guard.
int consumed(int *a, int n) { return __VERIFIER_nondet_int(); }

// Nor does one inside a havocked pointer return, whose call becomes hoisted storage.
char *hoisted(const char **names, int n) { char __hret0[__HAVOC_STR_MAX];
return __havoc_cstring_fill(__hret0, __HAVOC_STR_MAX); }

#define AT(p, i) p[i]

// An access whose expression is spelled in a macro is left unguarded.
int wrapped(int *a, int n) { return AT(a, n); }



// A loop havocking leaves empty is pruned, and its access with it.
int pruned(int *a, int n) {
  
  return 0;
}

// So is a statement that only reads beside a havocked call.
int vacuous(int *a, int n) {
  
  return 0;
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
    inclusive(__h2, __VERIFIER_nondet_int());
  }
  {
    char __h3[__HAVOC_STR_MAX];
    char __h4[__HAVOC_STR_MAX];
    copy(__havoc_cstring_fill(__h3, __HAVOC_STR_MAX), __havoc_cstring_fill(__h4, __HAVOC_STR_MAX), __VERIFIER_nondet_ulong());
  }
  {
    int __h5[4];
    for (int __i0 = 0; __i0 < 4; ++__i0)
      __h5[__i0] = __VERIFIER_nondet_int();
    int __h6[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h6[__i0] = __VERIFIER_nondet_int();
    pair(__h5, __h6, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h7[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h7[__i0] = __VERIFIER_nondet_int();
    raised(__h7, __VERIFIER_nondet_int());
  }
  {
    int __h8[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h8[__i0] = __VERIFIER_nondet_int();
    moved(__h8, __VERIFIER_nondet_int());
  }
  {
    int __h9[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h9[__i0] = __VERIFIER_nondet_int();
    shifted(__h9, __VERIFIER_nondet_int());
  }
  {
    int __h10[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h10[__i0] = __VERIFIER_nondet_int();
    partial(__h10, __VERIFIER_nondet_int());
  }
  {
    int __h11[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h11[__i0] = __VERIFIER_nondet_int();
    scaled(__h11, __VERIFIER_nondet_int());
  }
  {
    int __h12[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h12[__i0] = __VERIFIER_nondet_int();
    local(__h12, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h13[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h13[__i0] = __VERIFIER_nondet_int();
    global(__h13, __VERIFIER_nondet_int());
  }
  {
    struct Rec __h14[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 3; ++__i1)
        __h14[__i0].vals[__i1] = __VERIFIER_nondet_int();
    int __h15[2][5];
    __VERIFIER_nondet_memory(__h15, sizeof(__h15));
    field(__h14, __VERIFIER_nondet_int(), __h15, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    char __h16[__HAVOC_STR_MAX];
    into(__havoc_cstring_fill(__h16, __HAVOC_STR_MAX), __VERIFIER_nondet_int());
  }
  {
    int __h17[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h17[__i0] = __VERIFIER_nondet_int();
    unknown(__h17, __VERIFIER_nondet_int());
  }
  {
    int __h18[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h18[__i0] = __VERIFIER_nondet_int();
    measure(__h18, __VERIFIER_nondet_int());
  }
  {
    char __h19[__HAVOC_STR_MAX];
    fill(__havoc_cstring_fill(__h19, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    char __h20[__HAVOC_STR_MAX];
    print(__havoc_cstring_fill(__h20, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __VERIFIER_nondet_ulong());
  }
  {
    int __h21[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h21[__i0] = __VERIFIER_nondet_int();
    past(__h21, __VERIFIER_nondet_int());
  }
  {
    alone(__VERIFIER_nondet_int());
  }
  {
    char __h22[21];
    char __h23[21];
    padded(__havoc_cstring_fill(__h22, 21), __havoc_cstring_fill(__h23, 21), __VERIFIER_nondet_ulong());
  }
  {
    int __h24[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h24[__i0] = __VERIFIER_nondet_int();
    strided(__h24, __VERIFIER_nondet_int());
  }
  {
    int __h25[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h25[__i0] = __VERIFIER_nondet_int();
    twice(__h25, __VERIFIER_nondet_int());
  }
  {
    int __h26[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h26[__i0] = __VERIFIER_nondet_int();
    scan(__h26, __VERIFIER_nondet_int());
  }
  {
    int __h27[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h27[__i0] = __VERIFIER_nondet_int();
    gated(__h27, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h28[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h28[__i0] = __VERIFIER_nondet_int();
    chosen(__h28, __VERIFIER_nondet_int());
  }
  {
    int __h29[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h29[__i0] = __VERIFIER_nondet_int();
    tested(__h29, __VERIFIER_nondet_int());
  }
  {
    int __h30[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h30[__i0] = __VERIFIER_nondet_int();
    unbraced(__h30, __VERIFIER_nondet_int(), __VERIFIER_nondet_int());
  }
  {
    int __h31[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h31[__i0] = __VERIFIER_nondet_int();
    consumed(__h31, __VERIFIER_nondet_int());
  }
  {
    int __h32[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h32[__i0] = __VERIFIER_nondet_int();
    wrapped(__h32, __VERIFIER_nondet_int());
  }
  {
    int __h33[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h33[__i0] = __VERIFIER_nondet_int();
    pruned(__h33, __VERIFIER_nondet_int());
  }
  {
    int __h34[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h34[__i0] = __VERIFIER_nondet_int();
    vacuous(__h34, __VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
