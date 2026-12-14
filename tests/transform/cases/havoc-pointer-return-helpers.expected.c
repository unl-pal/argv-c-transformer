#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct item {
  int id;
};

struct point {
  int x;
  int y;
};





#define FIND(id) find(id)
#define FIRST_ID(id) (__havoc_ret1()->id)

static struct item *__havoc_ret0(void) {
  static struct item __hret0[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret0[__i0].id = __VERIFIER_nondet_int();
  return __hret0;
}

static struct item *__havoc_ret1(void) {
  static struct item __hret1[__HAVOC_ARRAY_ELEMS];
  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
    __hret1[__i0].id = __VERIFIER_nondet_int();
  return __hret1;
}

/* Each call gets its own helper; the comment stays with its function. */
int via_macros(int id) {
  struct item *it = __havoc_ret0();
  return it->id + FIRST_ID(id + 1);
}

int discarded_and_pruned(int id) {
  
  
  return id;
}





static char *__havoc_ret4(void) {
  static char __hret4[__HAVOC_STR_MAX];
  return __havoc_cstring_fill(__hret4, __HAVOC_STR_MAX);
}

int original_main(int argc, char **argv) {
  char *n = __havoc_ret4();
  return n[0];
}

int main(void) {
  {
    via_macros(__VERIFIER_nondet_int());
  }
  {
    discarded_and_pruned(__VERIFIER_nondet_int());
  }
  {
    int argc = __HAVOC_ARGC();
    original_main(argc, __havoc_argv_fill(argc));
  }
  if (0) reach_error();
  return 0;
}
