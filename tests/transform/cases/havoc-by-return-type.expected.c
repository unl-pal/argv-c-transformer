#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"







static char *__havoc_ret0(void) {
  static char __hret0[__HAVOC_STR_MAX];
  return __havoc_cstring_fill(__hret0, __HAVOC_STR_MAX);
}

static int *__havoc_ret1(void) {
  static int __hret1[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret1[__i0] = __VERIFIER_nondet_int();
  return __hret1;
}

int compute(int n) {
  int a = __VERIFIER_nondet_int();
  
  char *s = __havoc_ret0();
  int *b = __havoc_ret1();
  float f = __VERIFIER_nondet_float();
  return a + s[0] + b[0] + (int)f;
}

int main(void) {
  {
    compute(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
