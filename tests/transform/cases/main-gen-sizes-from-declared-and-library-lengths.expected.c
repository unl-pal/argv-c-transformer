#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <string.h>

// A declared char bound sizes the storage, plus one byte for the fill's terminator.
void clear(char buf[32]) { memset(buf, 0, 32); }

// A constant library length is in bytes: 64 of them is 16 ints.
void zero(int *p) { memset(p, 0, 64); }

// The larger of the default and the evidence wins.
void small(int *p) { memset(p, 0, 4); }

// With no other evidence the declared bound still sizes the storage.
int first(char name[8]) { return name[0]; }

int main(void) {
  {
    char __h0[33];
    clear(__havoc_cstring_fill(__h0, 33));
  }
  {
    int __h1[16];
    for (int __i0 = 0; __i0 < 16; ++__i0)
      __h1[__i0] = __VERIFIER_nondet_int();
    zero(__h1);
  }
  {
    int __h2[__HAVOC_ARRAY_ELEMS];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h2[__i0] = __VERIFIER_nondet_int();
    small(__h2);
  }
  {
    char __h3[9];
    first(__havoc_cstring_fill(__h3, 9));
  }
  if (0) reach_error();
  return 0;
}
