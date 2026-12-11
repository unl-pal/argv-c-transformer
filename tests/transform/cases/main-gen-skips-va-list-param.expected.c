#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <stdarg.h>

/* va_list is a builtin array of a compiler-internal record with no spelling:
 * a forward declaration of its tag would name a different type, so `vlog` is
 * not harnessed. */
int vlog(const char *fmt, va_list ap) {
  return fmt[0] + va_arg(ap, int);
}

int keep(int n) { return n + 1; }

int main(void) {
  {
    keep(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
