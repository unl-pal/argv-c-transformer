#include <assert.h>

int g;

void check(int a, int b) {
  if (a > 0)
    assert(b > 0);
  else
    g = 1;
  g += (assert(a != b), a);
}
