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

int run(int n) {
  char *s = __havoc_ret0();
  return __VERIFIER_nondet_int() + s[0];
}

int main(void) {
  {
    run(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
