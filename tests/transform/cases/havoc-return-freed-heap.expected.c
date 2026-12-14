#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <stdlib.h>

struct Buf {
  int len;
  int cap;
};

struct Holder {
  struct Buf *buf;
};





// Freed through the variable it initializes.
int plain(void) {
  struct Buf *__hret0 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret0[__i0].len = __VERIFIER_nondet_int();
    __hret0[__i0].cap = __VERIFIER_nondet_int();
  }
  struct Buf *b = __hret0;
  int n = b->len;
  free(b);
  return n;
}

// Assigned inside a condition, freed later.
int in_condition(void) {
  char *s;
  char *__hret1 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  if (!(s = __havoc_cstring_fill(__hret1, __HAVOC_STR_MAX))) return -1;
  int c = s[0];
  free(s);
  return c;
}

// Stored in a struct field through a pointer, and freed through it.
int field_arrow(struct Holder *h) {
  struct Buf *__hret2 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret2[__i0].len = __VERIFIER_nondet_int();
    __hret2[__i0].cap = __VERIFIER_nondet_int();
  }
  h->buf = __hret2;
  int n = h->buf->len;
  free(h->buf);
  return n;
}

// Grown with realloc.
int grow(int n) {
  char *__hret3 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret3, __HAVOC_STR_MAX);
  s = realloc(s, n + 1);
  int c = s[0];
  free(s);
  return c;
}

// Freed through a chain of copies.
int alias_chain(void) {
  unsigned char *__hret4 = malloc(sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  __VERIFIER_nondet_memory(__hret4, sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  void *p = (void *)__hret4;
  void *q;
  unsigned char *r;
  q = p;
  r = q;
  int c = r[0];
  free(r);
  return c;
}

// Copied into a struct field and freed through it.
int alias_field(void) {
  struct Holder h;
  struct Buf *__hret5 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret5[__i0].len = __VERIFIER_nondet_int();
    __hret5[__i0].cap = __VERIFIER_nondet_int();
  }
  struct Buf *b = __hret5;
  h.buf = b;
  int n = h.buf->len;
  free(h.buf);
  return n;
}

// Initialized to NULL before the result is stored.
int null_first(int flag) {
  char *s = NULL;
  char *__hret6 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  if (flag) s = __havoc_cstring_fill(__hret6, __HAVOC_STR_MAX);
  int c = s ? s[0] : 0;
  free(s);
  return c;
}

// Known gap: overwritten before the free, so the result never reaches it and its heap
// storage leaks. Needs reaching definitions to keep on the stack.
int alias_overwritten(void) {
  char *__hret7 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret7, __HAVOC_STR_MAX);
  char *t = s;
  int c = t[0];
  t = malloc(4);
  free(t);
  return c;
}

int main(void) {
  {
    plain();
  }
  {
    in_condition();
  }
  {
    struct Holder __h0[__HAVOC_ARRAY_ELEMS];
    struct Buf __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
      for (int __i1 = 0; __i1 < __HAVOC_ARRAY_ELEMS; ++__i1) {
        __h0_0[__i0][__i1].len = __VERIFIER_nondet_int();
        __h0_0[__i0][__i1].cap = __VERIFIER_nondet_int();
      }
    }
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].buf = __h0_0[__i0];
    field_arrow(__h0);
  }
  {
    grow(__VERIFIER_nondet_int());
  }
  {
    alias_chain();
  }
  {
    alias_field();
  }
  {
    null_first(__VERIFIER_nondet_int());
  }
  {
    alias_overwritten();
  }
  if (0) reach_error();
  return 0;
}
