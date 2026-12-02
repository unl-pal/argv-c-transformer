#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

typedef struct { void (*mdelay)(unsigned ms); } UTIL;

static UTIL util;

#define MDELAY(n) (((void)0))

int init(int v) {
  MDELAY(10);
  return v + 1;
}

int main(void) {
  {
    init(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
