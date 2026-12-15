#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

/* Walks to the NULL sentinel, as with argv, environ or a header list. */
int count_until_null(char **headers) {
  int count = 0;
  for (char **p = headers; *p; ++p)
    count++;
  return count;
}

/* Bounded by its count, so it never reaches the NULL past the counted elements. */
int count_by_length(char **items, int n) {
  int total = 0;
  for (int i = 0; i < n; i++)
    total += items[i][0];
  return total;
}

int main(void) {
  {
    char *__h0[__HAVOC_ARRAY_ELEMS + 1];
    char __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h0[__i0] = __havoc_cstring_fill(__h0_0[__i0], __HAVOC_STR_MAX);
    __h0[__HAVOC_ARRAY_ELEMS] = 0;
    count_until_null(__h0);
  }
  {
    char *__h1[__HAVOC_ARRAY_ELEMS + 1];
    char __h1_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];
    for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)
      __h1[__i0] = __havoc_cstring_fill(__h1_0[__i0], __HAVOC_STR_MAX);
    __h1[__HAVOC_ARRAY_ELEMS] = 0;
    int __h2 = __VERIFIER_nondet_int();
    if (__h2 < 0 || __h2 >= (__HAVOC_ARRAY_ELEMS + 1)) abort();
    count_by_length(__h1, __h2);
  }
  if (0) reach_error();
  return 0;
}
