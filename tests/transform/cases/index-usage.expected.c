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

// A constant raise shifts the link, so n stays one further below the storage size.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// Moving a pointer by a constant shifts every index into it.
int moved(int *a, int n) {
  a += 2;
  return a[n] + a[9];
}

// A raise in a loop has no constant total, so the link is dropped.
int looped(int *a, int n) {
  while (a[0] > n) n++;
  return a[n];
}

// Shifting, masking or a remainder never raises a non-negative integer, so the link stays.
int shifted(int *a, int n) {
  n >>= 1;
  n &= 0xff;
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

// A fortified call's object size is the destination's capacity, not a length (macOS's memcpy).
void fortified(char *src, int n) {
  char buf[16];
  __builtin___memcpy_chk(buf, src, n, __builtin_object_size(buf, 0));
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

// A constant byte length grows typed storage to the elements it covers, and opaque storage to
// the bytes.
void clear(int *a, void *b) {
  memset(a, 0, 100);
  memset(b, 0, 200);
}

// Either arm of a conditional index may run, so the larger one sizes the storage.
int either(int *a, int c) { return a[c ? 50 : 0]; }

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

// A local that only ever copies the pointer is followed as the pointer.
int alias_sum(int *a, int n) {
  int *p;
  p = a;
  int *q = p;
  int s = 0;
  for (int i = 0; i < n; i++) s += q[i];
  return s;
}

// A call Clang couldn't resolve has no prototype, so n is no length.
int unresolved(char *s, int n) { return measure(s, n, UNDEFINED_FLAG); }

// Stepping an alias shifts the param it copies.
int alias_step(int *a, int n) {
  int *q = a;
  q++;
  return q[n];
}

int main(void) {
  {
    int __h0[(64 > __HAVOC_ARRAY_ELEMS ? 64 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (64 > __HAVOC_ARRAY_ELEMS ? 64 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h0[__i0] = __VERIFIER_nondet_int();
    sum64(__h0, __VERIFIER_nondet_int());
  }
  {
    int __h1[(100 > __HAVOC_ARRAY_ELEMS ? 100 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (100 > __HAVOC_ARRAY_ELEMS ? 100 : __HAVOC_ARRAY_ELEMS); ++__i0)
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
    int __h4[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h4[__i0] = __VERIFIER_nondet_int();
    int __h5 = __VERIFIER_nondet_int();
    if (__h5 < 0 || __h5 >= (__HAVOC_ARRAY_ELEMS + 1)) abort();
    down(__h4, __h5);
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
    if (__h14 < 0 || __h14 >= (__HAVOC_ARRAY_ELEMS - 1)) abort();
    raised(__h13, __h14);
  }
  {
    int __h15[(12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h15[__i0] = __VERIFIER_nondet_int();
    int __h16 = __VERIFIER_nondet_int();
    if (__h16 < 0 || __h16 >= ((12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS) - 2)) abort();
    moved(__h15, __h16);
  }
  {
    int __h17[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h17[__i0] = __VERIFIER_nondet_int();
    looped(__h17, __VERIFIER_nondet_int());
  }
  {
    int __h18[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h18[__i0] = __VERIFIER_nondet_int();
    int __h19 = __VERIFIER_nondet_int();
    if (__h19 < 0 || __h19 >= __HAVOC_ARRAY_ELEMS) abort();
    shifted(__h18, __h19);
  }
  {
    int __h20[(12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h20[__i0] = __VERIFIER_nondet_int();
    bubble(__h20);
  }
  {
    int __h21[(12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h21[__i0] = __VERIFIER_nondet_int();
    insertion(__h21);
  }
  {
    int __h22[(12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h22[__i0] = __VERIFIER_nondet_int();
    smallest(__h22);
  }
  {
    int __h23[(12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (12 > __HAVOC_ARRAY_ELEMS ? 12 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h23[__i0] = __VERIFIER_nondet_int();
    pick(__h23, __VERIFIER_nondet_int());
  }
  {
    grow();
  }
  {
    int __h24[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h24[__i0] = __VERIFIER_nondet_int();
    read_written(__h24);
  }
  {
    int __h25[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h25[__i0] = __VERIFIER_nondet_int();
    int __h26 = __VERIFIER_nondet_int();
    if (__h26 < 0 || __h26 >= __HAVOC_ARRAY_ELEMS) abort();
    partial(__h25, __h26);
  }
  {
    int __h27[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h27[__i0] = __VERIFIER_nondet_int();
    scaled(__h27, __VERIFIER_nondet_int());
  }
  {
    int __h28[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h28[__i0] = __VERIFIER_nondet_int();
    int __h29 = __VERIFIER_nondet_int();
    if (__h29 < 0 || __h29 >= 4) abort();
    int __h30 = __VERIFIER_nondet_int();
    if (__h30 < 0 || __h30 >= __HAVOC_ARRAY_ELEMS) abort();
    local(__h28, __h29, __h30);
  }
  {
    int __h31[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h31[__i0] = __VERIFIER_nondet_int();
    int __h32 = __VERIFIER_nondet_int();
    if (__h32 < 0 || __h32 >= 11) abort();
    global(__h31, __h32);
  }
  {
    struct Rec __h33[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 3; ++__i1)
        __h33[__i0].vals[__i1] = __VERIFIER_nondet_int();
    int __h34 = __VERIFIER_nondet_int();
    if (__h34 < 0 || __h34 >= 3) abort();
    int __h35[2][5];
    __VERIFIER_nondet_memory(__h35, sizeof(__h35));
    int __h36 = __VERIFIER_nondet_int();
    if (__h36 < 0 || __h36 >= 2) abort();
    int __h37 = __VERIFIER_nondet_int();
    if (__h37 < 0 || __h37 >= 5) abort();
    field(__h33, __h34, __h35, __h36, __h37);
  }
  {
    char __h38[__HAVOC_STR_MAX];
    int __h39 = __VERIFIER_nondet_int();
    if (__h39 < 0 || __h39 >= 17 || __h39 >= (__HAVOC_STR_MAX + 1)) abort();
    into(__havoc_cstring_fill(__h38, __HAVOC_STR_MAX), __h39);
  }
  {
    char __h40[__HAVOC_STR_MAX];
    int __h41 = __VERIFIER_nondet_int();
    if (__h41 < 0 || __h41 >= 17 || __h41 >= (__HAVOC_STR_MAX + 1)) abort();
    fortified(__havoc_cstring_fill(__h40, __HAVOC_STR_MAX), __h41);
  }
  {
    int __h42[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h42[__i0] = __VERIFIER_nondet_int();
    unknown(__h42, __VERIFIER_nondet_int());
  }
  {
    int __h43[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h43[__i0] = __VERIFIER_nondet_int();
    measure(__h43, __VERIFIER_nondet_int());
  }
  {
    char __h44[__HAVOC_STR_MAX];
    int __h45 = __VERIFIER_nondet_int();
    if (__h45 < 0 || __h45 >= (__HAVOC_STR_MAX + 1)) abort();
    fill(__havoc_cstring_fill(__h44, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __h45);
  }
  {
    char __h46[__HAVOC_STR_MAX];
    unsigned long __h47 = __VERIFIER_nondet_ulong();
    if (__h47 >= (__HAVOC_STR_MAX + 1)) abort();
    print(__havoc_cstring_fill(__h46, __HAVOC_STR_MAX), __VERIFIER_nondet_int(), __h47);
  }
  {
    int __h48[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h48[__i0] = __VERIFIER_nondet_int();
    past(__h48, __VERIFIER_nondet_int());
  }
  {
    int __h49 = __VERIFIER_nondet_int();
    if (__h49 < 0 || __h49 >= 16) abort();
    alone(__h49);
  }
  {
    char __h50[(21 > __HAVOC_STR_MAX ? 21 : __HAVOC_STR_MAX)];
    char __h51[(21 > __HAVOC_STR_MAX ? 21 : __HAVOC_STR_MAX)];
    unsigned long __h52 = __VERIFIER_nondet_ulong();
    if (__h52 >= ((21 > __HAVOC_STR_MAX ? 21 : __HAVOC_STR_MAX) - 19)) abort();
    padded(__havoc_cstring_fill(__h50, (21 > __HAVOC_STR_MAX ? 21 : __HAVOC_STR_MAX)), __havoc_cstring_fill(__h51, (21 > __HAVOC_STR_MAX ? 21 : __HAVOC_STR_MAX)), __h52);
  }
  {
    int __h53[(25 > __HAVOC_ARRAY_ELEMS ? 25 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (25 > __HAVOC_ARRAY_ELEMS ? 25 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h53[__i0] = __VERIFIER_nondet_int();
    unsigned char __h54[(200 > __HAVOC_BLOCK_MAX ? 200 : __HAVOC_BLOCK_MAX)];
    __VERIFIER_nondet_memory(__h54, sizeof(__h54));
    clear(__h53, (void *)__h54);
  }
  {
    int __h55[(51 > __HAVOC_ARRAY_ELEMS ? 51 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (51 > __HAVOC_ARRAY_ELEMS ? 51 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h55[__i0] = __VERIFIER_nondet_int();
    either(__h55, __VERIFIER_nondet_int());
  }
  {
    int __h56[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h56[__i0] = __VERIFIER_nondet_int();
    strided(__h56, __VERIFIER_nondet_int());
  }
  {
    int __h57[(2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h57[__i0] = __VERIFIER_nondet_int();
    int __h58 = __VERIFIER_nondet_int();
    if (__h58 < 0 || __h58 >= ((2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS) - 1)) abort();
    twice(__h57, __h58);
  }
  {
    int __h59[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h59[__i0] = __VERIFIER_nondet_int();
    int __h60 = __VERIFIER_nondet_int();
    if (__h60 < 0 || __h60 >= (__HAVOC_ARRAY_ELEMS + 1)) abort();
    alias_sum(__h59, __h60);
  }
  {
    char __h61[__HAVOC_STR_MAX];
    unresolved(__havoc_cstring_fill(__h61, __HAVOC_STR_MAX), __VERIFIER_nondet_int());
  }
  {
    int __h62[(2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS)];
    for (int __i0 = 0; __i0 < (2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS); ++__i0)
      __h62[__i0] = __VERIFIER_nondet_int();
    int __h63 = __VERIFIER_nondet_int();
    if (__h63 < 0 || __h63 >= ((2 > __HAVOC_ARRAY_ELEMS ? 2 : __HAVOC_ARRAY_ELEMS) - 1)) abort();
    alias_step(__h62, __h63);
  }
  if (0) reach_error();
  return 0;
}
