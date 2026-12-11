#include <stdarg.h>

/* va_list is a builtin array of a compiler-internal record with no spelling:
 * a forward declaration of its tag would name a different type, so `vlog` is
 * not harnessed. */
int vlog(const char *fmt, va_list ap) {
  return fmt[0] + va_arg(ap, int);
}

int keep(int n) { return n + 1; }
