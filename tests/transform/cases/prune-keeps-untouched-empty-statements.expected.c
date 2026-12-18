#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

int g;


void untouched(int x) {
  for (int i = 0; i < 1000; i++);
  if (x > 3) {}
  while (x > 5) {}
  g = x;
}

void hollowed(int x) {
  
  
  g = x;
}

int main(void) {
  {
    untouched(__VERIFIER_nondet_int());
  }
  {
    hollowed(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
