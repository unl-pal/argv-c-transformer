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

// Stored in a struct field and freed through it.
int field(void) {
  struct Holder h;
  struct Buf *__hret2 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret2[__i0].len = __VERIFIER_nondet_int();
    __hret2[__i0].cap = __VERIFIER_nondet_int();
  }
  h.buf = __hret2;
  int n = h.buf->len;
  free(h.buf);
  return n;
}

// The same through a pointer to the struct.
int field_arrow(struct Holder *h) {
  struct Buf *__hret3 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret3[__i0].len = __VERIFIER_nondet_int();
    __hret3[__i0].cap = __VERIFIER_nondet_int();
  }
  h->buf = __hret3;
  int n = h->buf->len;
  free(h->buf);
  return n;
}

// Freed through a local copy.
int alias(void) {
  unsigned char *__hret4 = malloc(sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  __VERIFIER_nondet_memory(__hret4, sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  void *p = (void *)__hret4;
  unsigned char *q = p;
  int c = q[0];
  free(q);
  return c;
}

// Grown with realloc.
int grow(int n) {
  char *__hret5 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret5, __HAVOC_STR_MAX);
  s = realloc(s, n + 1);
  int c = s[0];
  free(s);
  return c;
}

// Freed through a chain of copies.
int alias_chain(void) {
  unsigned char *__hret6 = malloc(sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  __VERIFIER_nondet_memory(__hret6, sizeof(unsigned char) * __HAVOC_BLOCK_MAX);
  void *p = (void *)__hret6;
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
  struct Buf *__hret7 = malloc(sizeof(struct Buf) * __HAVOC_ARRAY_ELEMS);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {
    __hret7[__i0].len = __VERIFIER_nondet_int();
    __hret7[__i0].cap = __VERIFIER_nondet_int();
  }
  struct Buf *b = __hret7;
  h.buf = b;
  int n = h.buf->len;
  free(h.buf);
  return n;
}

// Initialized to NULL before the result is stored.
int null_first(int flag) {
  char *s = NULL;
  char *__hret8 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  if (flag) s = __havoc_cstring_fill(__hret8, __HAVOC_STR_MAX);
  int c = s ? s[0] : 0;
  free(s);
  return c;
}

// Two havocked calls stored in one variable: each is decided on its own.
int restored(void) {
  char *__hret9 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret9, __HAVOC_STR_MAX);
  int c = s[0];
  char *__hret10 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  s = __havoc_cstring_fill(__hret10, __HAVOC_STR_MAX);
  c += s[0];
  free(s);
  return c;
}

// Known gap: overwritten before the free, so the result never reaches it and its heap
// storage leaks. Needs reaching definitions to keep on the stack.
int alias_overwritten(void) {
  char *__hret11 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret11, __HAVOC_STR_MAX);
  char *t = s;
  int c = t[0];
  t = malloc(4);
  free(t);
  return c;
}

// Known gap, as above, through the result's own variable.
int target_overwritten(void) {
  char *__hret12 = malloc(sizeof(char) * __HAVOC_STR_MAX);
  char *s = __havoc_cstring_fill(__hret12, __HAVOC_STR_MAX);
  int c = s[0];
  s = malloc(4);
  free(s);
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
    field();
  }
  {
    alias();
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
    restored();
  }
  {
    alias_overwritten();
  }
  {
    target_overwritten();
  }
  if (0) reach_error();
  return 0;
}
