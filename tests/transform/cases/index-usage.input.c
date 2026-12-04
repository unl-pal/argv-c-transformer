#include <string.h>

// A constant loop bound sizes the storage exactly; the unrelated integer is not clamped.
int sum64(int *a, int scale) {
  int s = 0;
  for (int i = 0; i < 64; i++) s += a[i];
  return s * scale;
}

// A constant index past the default grows the storage.
int last(int *a) { return a[99]; }

// n + 1 is indexed, so n stays one below the storage size.
int next(int *a, int n) { return a[n + 1]; }

// An inclusive bound indexes n itself.
int inclusive(int *a, int n) {
  int s = 0;
  for (int i = 0; i <= n; i++) s += a[i];
  return s;
}

// Counting down from n - 1 reaches index n - 1.
int down(int *a, int n) {
  int s = 0;
  for (int i = n - 1; i >= 0; i--) s += a[i];
  return s;
}

// A library length bounds the bytes it touches in both buffers.
void copy(char *dst, const char *src, unsigned long n) { memcpy(dst, src, n); }

// Each integer is clamped against the pointer it indexes.
int pair(int a[4], int *b, int i, int j) { return a[i] + b[j]; }

// Stepping the pointer can't be followed; n controls the loop that uses it, so only n is clamped.
int walk(int *a, int n, int k) {
  int s = 0;
  while (n-- > 0) s += *a++;
  return s + k;
}

// Raising a bounding integer drops its link, but it still reaches the index.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// A file-scope integer nothing writes is a constant.
static int SIZE = 12;

// The inner limit subtracts the outer loop variable at its smallest.
void bubble(int *a) {
  for (int i = 0; i < SIZE - 1; i++)
    for (int j = 0; j < SIZE - i - 1; j++)
      if (a[j] > a[j + 1]) {
        int t = a[j];
        a[j] = a[j + 1];
        a[j + 1] = t;
      }
}

// A local is bounded by every value assigned to it; decrements only lower it.
void insertion(int *a) {
  for (int i = 0; i < SIZE; i++) {
    int val = a[i];
    int j = i - 1;
    while (j >= 0 && a[j] > val) {
      a[j + 1] = a[j];
      j--;
    }
    a[j + 1] = val;
  }
}

// Each assignment is bounded where it happens.
int smallest(int *a) {
  int min = 0;
  for (int j = 1; j < SIZE; j++)
    if (a[j] < a[min]) min = j;
  return min;
}

// x % SIZE stays below SIZE.
int pick(int *a, int x) { return a[x % SIZE]; }

static int written = 4;
void grow(void) { written++; }

// A global something writes is not a constant.
int read_written(int *a) {
  int s = 0;
  for (int i = 0; i < written; i++) s += a[i];
  return s;
}

// Indices still link when other uses can't be followed; k reaches nothing and is left alone.
int partial(int *a, int n, int k) {
  int *b = a + 1;
  return a[n] + b[0] + k;
}

// An integer in an index the analysis can't bound is clamped to the smallest storage.
int scaled(int *a, int n, int k) { return a[n * 2] + k; }

// A local that only ever copies the pointer is followed as the pointer.
int alias_sum(int *a, int n) {
  int *p;
  p = a;
  int *q = p;
  int s = 0;
  for (int i = 0; i < n; i++) s += q[i];
  return s;
}

// A pointer passed to a call Clang couldn't resolve is treated as a library call.
int unresolved(char *s, int n) { return measure(s, n, UNDEFINED_FLAG); }
