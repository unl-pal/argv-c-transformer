#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct box {
  int n;
  char *name;
};

struct flat {
  int a;
  int b;
};













int keeps_flat_record(void) {
  struct flat f = {0, 0};
  
  return f.a;
}

int keeps_const_array(void) {
  const char *const names[2] = {"a", "b"};
  return __VERIFIER_nondet_int();
}

int main(void) {
  {
    keeps_flat_record();
  }
  {
    keeps_const_array();
  }
  if (0) reach_error();
  return 0;
}
