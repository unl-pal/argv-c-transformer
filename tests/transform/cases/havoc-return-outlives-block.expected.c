#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct value {
  int type;
};



static struct value *__havoc_ret0(void) {
  static struct value __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].type = __VERIFIER_nondet_int();
  return __hret0;
}

int walk(struct value *a) {
  while (a->type == 1) {
    if (a->type) {
      a = __havoc_ret0();
    }
  }
  return a->type;
}

int main(void) {
  {
    struct value __h0[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0].type = __VERIFIER_nondet_int();
    walk(__h0);
  }
  if (0) reach_error();
  return 0;
}
