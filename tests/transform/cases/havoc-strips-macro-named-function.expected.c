#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

struct pair { int a; int b; };


/* Only the name is spelled by a macro; the body is ordinary text. The
 * aggregate-returning call can't be havocked, so the body is stripped like
 * any other function's rather than shipped still calling `make`, whose
 * prototype goes once nothing calls it. `hook` keeps the declaration. */
#define API(name) api_##name
int API(first)(int n) ;

int (*hook)(int) = API(first);

int keep(int n) { return n + 1; }

int main(void) {
  {
    keep(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
