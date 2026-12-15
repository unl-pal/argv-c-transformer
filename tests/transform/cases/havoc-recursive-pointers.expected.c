#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <stddef.h>

struct node {
  int value;
  char *name;
  struct node *next;
};

struct tree {
  int key;
  struct tree *left;
  struct tree *right;
};

/* Walks the chain to its NULL; each node has its own name storage. */
int list_sum(struct node *n) {
  int sum = 0;
  for (; n != NULL; n = n->next)
    sum += n->value + n->name[0];
  return sum;
}

/* Every node's children are nodes until the last level, whose children are NULL. */
int tree_height(struct tree *t) {
  if (t == NULL) return 0;
  int l = __VERIFIER_nondet_int();
  int r = __VERIFIER_nondet_int();
  return 1 + (l > r ? l : r);
}



static struct node *__havoc_ret0(void) {
  static struct node __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].value = __VERIFIER_nondet_int();
  static char __hret0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].name = __havoc_cstring_fill(__hret0_0[__i0], __HAVOC_STR_MAX);
  static struct node __hret0_1[__HAVOC_ARRAY_ELEMS][1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      __hret0_1[__i0][__i1].value = __VERIFIER_nondet_int();
  static char __hret0_1_0[__HAVOC_ARRAY_ELEMS][1][__HAVOC_STR_MAX];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      __hret0_1[__i0][__i1].name = __havoc_cstring_fill(__hret0_1_0[__i0][__i1], __HAVOC_STR_MAX);
  static struct node __hret0_1_1[__HAVOC_ARRAY_ELEMS][1][1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        __hret0_1_1[__i0][__i1][__i2].value = __VERIFIER_nondet_int();
  static char __hret0_1_1_0[__HAVOC_ARRAY_ELEMS][1][1][__HAVOC_STR_MAX];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        __hret0_1_1[__i0][__i1][__i2].name = __havoc_cstring_fill(__hret0_1_1_0[__i0][__i1][__i2], __HAVOC_STR_MAX);
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      for (int __i2 = 0; __i2 < 1; ++__i2)
        __hret0_1_1[__i0][__i1][__i2].next = 0;
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    for (int __i1 = 0; __i1 < 1; ++__i1)
      __hret0_1[__i0][__i1].next = __hret0_1_1[__i0][__i1];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].next = __hret0_1[__i0];
  return __hret0;
}

/* A havocked return gets the same chain, in static storage. */
int first_two(int key) {
  struct node *n = __havoc_ret0();
  return n->value + n->next->value;
}

int main(void) {
  {
    struct node __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].value = __VERIFIER_nondet_int();
    char __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].name = __havoc_cstring_fill(__h0_0[__i0], __HAVOC_STR_MAX);
    struct node __h0_1[__HAVOC_ARRAY_ELEMS][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h0_1[__i0][__i1].value = __VERIFIER_nondet_int();
    char __h0_1_0[__HAVOC_ARRAY_ELEMS][1][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h0_1[__i0][__i1].name = __havoc_cstring_fill(__h0_1_0[__i0][__i1], __HAVOC_STR_MAX);
    struct node __h0_1_1[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h0_1_1[__i0][__i1][__i2].value = __VERIFIER_nondet_int();
    char __h0_1_1_0[__HAVOC_ARRAY_ELEMS][1][1][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h0_1_1[__i0][__i1][__i2].name = __havoc_cstring_fill(__h0_1_1_0[__i0][__i1][__i2], __HAVOC_STR_MAX);
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h0_1_1[__i0][__i1][__i2].next = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h0_1[__i0][__i1].next = __h0_1_1[__i0][__i1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].next = __h0_1[__i0];
    list_sum(__h0);
  }
  {
    struct tree __h1[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0].key = __VERIFIER_nondet_int();
    struct tree __h1_0[__HAVOC_ARRAY_ELEMS][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_0[__i0][__i1].key = __VERIFIER_nondet_int();
    struct tree __h1_0_0[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_0[__i0][__i1][__i2].key = __VERIFIER_nondet_int();
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_0[__i0][__i1][__i2].left = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_0[__i0][__i1][__i2].right = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_0[__i0][__i1].left = __h1_0_0[__i0][__i1];
    struct tree __h1_0_1[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_1[__i0][__i1][__i2].key = __VERIFIER_nondet_int();
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_1[__i0][__i1][__i2].left = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_0_1[__i0][__i1][__i2].right = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_0[__i0][__i1].right = __h1_0_1[__i0][__i1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0].left = __h1_0[__i0];
    struct tree __h1_1[__HAVOC_ARRAY_ELEMS][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_1[__i0][__i1].key = __VERIFIER_nondet_int();
    struct tree __h1_1_0[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_0[__i0][__i1][__i2].key = __VERIFIER_nondet_int();
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_0[__i0][__i1][__i2].left = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_0[__i0][__i1][__i2].right = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_1[__i0][__i1].left = __h1_1_0[__i0][__i1];
    struct tree __h1_1_1[__HAVOC_ARRAY_ELEMS][1][1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_1[__i0][__i1][__i2].key = __VERIFIER_nondet_int();
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_1[__i0][__i1][__i2].left = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        for (int __i2 = 0; __i2 < 1; ++__i2)
          __h1_1_1[__i0][__i1][__i2].right = 0;
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      for (int __i1 = 0; __i1 < 1; ++__i1)
        __h1_1[__i0][__i1].right = __h1_1_1[__i0][__i1];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0].right = __h1_1[__i0];
    tree_height(__h1);
  }
  {
    first_two(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
