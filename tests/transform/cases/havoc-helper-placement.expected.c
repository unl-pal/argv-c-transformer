#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"

#include <stddef.h>

struct agg {
  int a;
};

struct list {
  void *data;
  struct list *next;
} *list_new(void *);

int first(void), second(void);
void *make(int n);
struct agg get_agg(void);

#define INIT(seed) state = __havoc_ret0()
#define DEFINE_TEST(name) int name(void) {
#define END_TEST }

static void *__havoc_ret0(void) {
  static unsigned char __hret0[__HAVOC_BLOCK_MAX];
  __VERIFIER_nondet_memory(__hret0, sizeof(__hret0));
  return (void *)__hret0;
}

/* Discarded for its aggregate call; the helper for INIT stays, and the next one is intact. */


static void *__havoc_ret1(void) {
  static unsigned char __hret1[__HAVOC_BLOCK_MAX];
  __VERIFIER_nondet_memory(__hret1, sizeof(__hret1));
  return (void *)__hret1;
}

int create(int k) {
  int *t;
  t = __havoc_ret1();
  return t[0] + k;
}

static void *__havoc_ret2(void) {
  static unsigned char __hret2[__HAVOC_BLOCK_MAX];
  __VERIFIER_nondet_memory(__hret2, sizeof(__hret2));
  return (void *)__hret2;
}

DEFINE_TEST(macro_defined)
  int *p = __havoc_ret2();
  struct agg g = get_agg();
  return p[0] + g.a;
END_TEST

static void *__havoc_ret3(void) {
  static unsigned char __hret3[__HAVOC_BLOCK_MAX];
  __VERIFIER_nondet_memory(__hret3, sizeof(__hret3));
  return (void *)__hret3;
}

/*////////////////////
// A banner whose lines start with //
////////////////////*/
int under_banner(int v) {
  int *q = __havoc_ret3();
  return q[0] + v;
}

int main(void) {
  {
    create(__VERIFIER_nondet_int());
  }
  {
    under_banner(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
