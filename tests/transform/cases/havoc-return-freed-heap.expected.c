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





static struct Buf *__havoc_ret0(void) {
  struct Buf *__hret0 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret0[__i0].len = __VERIFIER_nondet_int();
    __hret0[__i0].cap = __VERIFIER_nondet_int();
  }
  return __hret0;
}

// Freed through the variable it initializes.
int plain(void) {
  struct Buf *b = __havoc_ret0();
  int n = b->len;
  free(b);
  return n;
}

static char *__havoc_ret1(void) {
  char *__hret1 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret1, __HAVOC_STR_MAX);
}

// Assigned inside a condition, freed later.
int in_condition(void) {
  char *s;
  if (!(s = __havoc_ret1())) return -1;
  int c = s[0];
  free(s);
  return c;
}

static struct Buf *__havoc_ret2(void) {
  struct Buf *__hret2 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret2[__i0].len = __VERIFIER_nondet_int();
    __hret2[__i0].cap = __VERIFIER_nondet_int();
  }
  return __hret2;
}

// Stored in a struct field through a pointer, and freed through it.
int field_arrow(struct Holder *h) {
  h->buf = __havoc_ret2();
  int n = h->buf->len;
  free(h->buf);
  return n;
}

static char *__havoc_ret3(void) {
  char *__hret3 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret3, __HAVOC_STR_MAX);
}

// Grown with realloc.
int grow(int n) {
  char *s = __havoc_ret3();
  s = realloc(s, n + 1);
  int c = s[0];
  free(s);
  return c;
}

static void *__havoc_ret4(void) {
  unsigned char *__hret4 = malloc(sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  __VERIFIER_nondet_memory(__hret4, sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  return (void *)__hret4;
}

// Freed through a chain of copies.
int alias_chain(void) {
  void *p = __havoc_ret4();
  void *q;
  unsigned char *r;
  q = p;
  r = q;
  int c = r[0];
  free(r);
  return c;
}

static struct Buf *__havoc_ret5(void) {
  struct Buf *__hret5 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret5[__i0].len = __VERIFIER_nondet_int();
    __hret5[__i0].cap = __VERIFIER_nondet_int();
  }
  return __hret5;
}

// Copied into a struct field and freed through it.
int alias_field(void) {
  struct Holder h;
  struct Buf *b = __havoc_ret5();
  h.buf = b;
  int n = h.buf->len;
  free(h.buf);
  return n;
}

static char *__havoc_ret6(void) {
  char *__hret6 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret6, __HAVOC_STR_MAX);
}

// Initialized to NULL before the result is stored.
int null_first(int flag) {
  char *s = NULL;
  if (flag) s = __havoc_ret6();
  int c = s ? s[0] : 0;
  free(s);
  return c;
}

static char *__havoc_ret7(void) {
  char *__hret7 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret7, __HAVOC_STR_MAX);
}

// Known gap: overwritten before the free, so the result never reaches it and its heap
// storage leaks. Needs reaching definitions to keep on the stack.
int alias_overwritten(void) {
  char *s = __havoc_ret7();
  char *t = s;
  int c = t[0];
  t = malloc(4);
  free(t);
  return c;
}

static char *__havoc_ret8(void) {
  char *__hret8 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret8, __HAVOC_STR_MAX);
}

// Freed without ever being stored.
void direct(void) { free(__havoc_ret8()); }

static char *__havoc_ret9(void) {
  char *__hret9 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret9, __HAVOC_STR_MAX);
}

// Stored in and freed through an array element.
int element(void) {
  char *rows[2];
  rows[0] = __havoc_ret9();
  int c = rows[0][0];
  free(rows[0]);
  return c;
}

static char *__havoc_ret10(void) {
  char *__hret10 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  return __havoc_cstring_fill(__hret10, __HAVOC_STR_MAX);
}

// Stored through an out-pointer, freed through it.
int through_deref(char **out) {
  *out = __havoc_ret10();
  int c = (*out)[0];
  free(*out);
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
  {
    direct();
  }
  {
    element();
  }
  {
    char *__h1[__HAVOC_ARRAY_ELEMS + 1];
    char __h1_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0] = __havoc_cstring_fill(__h1_0[__i0], __HAVOC_STR_MAX);
    __h1[__HAVOC_ARRAY_ELEMS] = 0;
    through_deref(__h1);
  }
  if (0) reach_error();
  return 0;
}
