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

#define INIT(seed) state = make(seed)
#define DEFINE_TEST(name) int name(void) {
#define END_TEST }

/* Discarded for its aggregate call; the helper for INIT stays, and the next one is intact. */
static int discarded(int key) {
  void *state;
  struct agg g = get_agg();
  INIT(37);
  return key + g.a + (state != NULL);
}

int create(int k) {
  int *t;
  t = make(k);
  return t[0] + k;
}

DEFINE_TEST(macro_defined)
  int *p = make(1);
  struct agg g = get_agg();
  return p[0] + g.a;
END_TEST

/*////////////////////
// A banner whose lines start with //
////////////////////*/
int under_banner(int v) {
  int *q = make(2);
  return q[0] + v;
}
