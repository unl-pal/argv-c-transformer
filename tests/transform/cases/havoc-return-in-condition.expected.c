#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"



static int *__havoc_ret0(void) {
  static int __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0] = __VERIFIER_nondet_int();
  return __hret0;
}

// Pointer-returning call inside an if condition: the storage must hoist above
// the whole `if`, and the call is replaced in place.
int cond_if(void) {
  if (__havoc_ret0()[0])
    return 1;
  return 0;
}

static int *__havoc_ret1(void) {
  static int __hret1[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret1[__i0] = __VERIFIER_nondet_int();
  return __hret1;
}

// Same for a while condition, a distinct anchor.
int cond_while(void) {
  while (__havoc_ret1()[0])
    return 2;
  return 0;
}

static int *__havoc_ret2(void) {
  static int __hret2[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret2[__i0] = __VERIFIER_nondet_int();
  return __hret2;
}

// The call is the statement's first token, so the storage is inserted where the call starts.
void stmt_start(int v) { __havoc_ret2()[0] = v; }

int main(void) {
  {
    cond_if();
  }
  {
    cond_while();
  }
  {
    stmt_start(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
