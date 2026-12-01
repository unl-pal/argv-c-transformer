#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct item {
  int id;
};



// The havocked call is the first token of its statement, so its storage is
// inserted at the same location the call is replaced from.
void mark(int v) {
  struct item __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].id = __VERIFIER_nondet_int();
  __hret0->id = v;
}

int peek(void) {
  int r = 0;
  struct item __hret1[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret1[__i0].id = __VERIFIER_nondet_int();
  __hret1->id == 1 ? (r = 1) : 0;
  return r;
}

int main(void) {
  {
    mark(__VERIFIER_nondet_int());
  }
  {
    peek();
  }
  if (0) reach_error();
  return 0;
}
