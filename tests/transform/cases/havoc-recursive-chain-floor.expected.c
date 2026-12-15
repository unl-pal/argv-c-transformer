#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct node {
  int value;
  struct node *next;
};

/* Four nodes dereferenced without a NULL check: a caller passes at least four, so the chain
   is four long instead of havocRecursionDepth's three. */
int fourth(struct node *n) {
  return n->next->next->next->value;
}



static struct node *__havoc_ret0(void) {
  static struct node __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].value = __VERIFIER_nondet_int();
  static struct node __hret0_0[__HAVOC_ARRAY_ELEMS][1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      __hret0_0[__i0][__i1].value = __VERIFIER_nondet_int();
  static struct node __hret0_0_0[__HAVOC_ARRAY_ELEMS][1][1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        __hret0_0_0[__i0][__i1][__i2].value = __VERIFIER_nondet_int();
  static struct node __hret0_0_0_0[__HAVOC_ARRAY_ELEMS][1][1][1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        for (int __i3 = 0; __i3 < 1; ++__i3)
          __hret0_0_0_0[__i0][__i1][__i2][__i3].value = __VERIFIER_nondet_int();
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        for (int __i3 = 0; __i3 < 1; ++__i3)
          __hret0_0_0_0[__i0][__i1][__i2][__i3].next = 0;
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        __hret0_0_0[__i0][__i1][__i2].next = __hret0_0_0_0[__i0][__i1][__i2];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      __hret0_0[__i0][__i1].next = __hret0_0_0[__i0][__i1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].next = __hret0_0[__i0];
  return __hret0;
}

/* The same floor applies to a havocked return in this function. */
int fourth_of_head(void) {
  struct node *h = __havoc_ret0();
  return (*h).next[0].next->next->value;
}

int main(void) {
  {
    struct node __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].value = __VERIFIER_nondet_int();
    struct node __h0_0[__HAVOC_ARRAY_ELEMS][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h0_0[__i0][__i1].value = __VERIFIER_nondet_int();
    struct node __h0_0_0[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h0_0_0[__i0][__i1][__i2].value = __VERIFIER_nondet_int();
    struct node __h0_0_0_0[__HAVOC_ARRAY_ELEMS][1][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          for (int __i3 = 0; __i3 < 1; ++__i3)
            __h0_0_0_0[__i0][__i1][__i2][__i3].value = __VERIFIER_nondet_int();
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          for (int __i3 = 0; __i3 < 1; ++__i3)
            __h0_0_0_0[__i0][__i1][__i2][__i3].next = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h0_0_0[__i0][__i1][__i2].next = __h0_0_0_0[__i0][__i1][__i2];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h0_0[__i0][__i1].next = __h0_0_0[__i0][__i1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].next = __h0_0[__i0];
    fourth(__h0);
  }
  {
    fourth_of_head();
  }
  if (0) reach_error();
  return 0;
}
