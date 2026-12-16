#include <stdarg.h>

/* No nondet value stands in for an argument list, whatever the target lowers
 * va_list to, so `vlog` is not harnessed. */
int vlog(const char *fmt, va_list ap) {
  return fmt[0] + va_arg(ap, int);
}

int keep(int n) { return n + 1; }
