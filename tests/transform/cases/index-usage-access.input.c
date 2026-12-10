#include <stdio.h>
#include <string.h>

// A constant loop bound grows the storage; the unrelated integer is not clamped.
int sum64(int *a, int scale) {
  int s = 0;
  for (int i = 0; i < 64; i++) s += a[i];
  return s * scale;
}

// A constant index past the default grows the storage.
int last(int *a) { return a[99]; }

// An inclusive bound indexes n itself.
int inclusive(int *a, int n) {
  int s = 0;
  for (int i = 0; i <= n; i++) s += a[i];
  return s;
}

// A library length bounds the bytes it touches in both buffers.
void copy(char *dst, const char *src, unsigned long n) { memcpy(dst, src, n); }

// Each integer is clamped against the pointer it indexes.
int pair(int a[4], int *b, int i, int j) { return a[i] + b[j]; }

// Raising a bounding integer drops its link, so it is left unclamped.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// Moving a pointer drops its links: a[n] no longer measures from the storage main passes.
int moved(int *a, int n) {
  a += 2;
  return a[n];
}

// Shifting, masking or a remainder never raises a non-negative integer, so the link stays.
int shifted(int *a, int n) {
  n >>= 1;
  n &= 0xff;
  return a[n];
}

// Indices still link beside uses the analysis ignores.
int partial(int *a, int n) {
  int *b = a + 1;
  return a[n] + b[0];
}

// An index the analysis can't bound links nothing, so n is left unclamped.
int scaled(int *a, int n) { return a[n * 2]; }

// An integer indexing a local array is clamped to its length, alongside the pointer it indexes.
int local(int *a, int i, int j) {
  int buf[4] = {0};
  return buf[i] + a[j];
}

int table[10];

// A global array bounds its index, through a loop limit too.
int global(int *a, int n) {
  int s = a[0];
  for (int i = 0; i < n; i++) s += table[i];
  return s;
}

struct Rec {
  int vals[3];
};

// A field array bounds its index; each dimension of a 2-D array bounds its own.
int field(struct Rec *r, int i, int g[2][5], int x, int y) { return r->vals[i] + g[x][y]; }

// A library length into a local buffer bounds it.
void into(char *src, int n) {
  char buf[16];
  memcpy(buf, src, n);
}

// An index into storage of unknown size bounds nothing.
int *cursor;
int unknown(int *a, int n) { return a[0] + cursor[n]; }

// sizeof is not evaluated, so its index bounds nothing.
unsigned long measure(int *a, int n) { return sizeof(a[n]); }

// Only a size_t argument is a length: memset's fill byte is a value and stays unclamped.
void fill(char *p, int c, int n) { memset(p, c, n); }

// A value printed into a buffer bounds nothing, and a literal format string is not a buffer.
void print(char *out, int v, unsigned long n) {
  char buf[8];
  snprintf(buf, sizeof buf, "%d", v);
  snprintf(out, n, "%s", buf);
}

// An offset past the array leaves no value in bounds, so the overflow is left for the verifier.
int past(int *a, int n) {
  char buf[4] = {0};
  return buf[n + 10] + a[0];
}

// An integer indexing a local array is clamped with no pointer param beside it.
int alone(int n) {
  char buf[16] = {0};
  return buf[n];
}

// A library length past the default grows the storage it touches.
void padded(char *dst, const char *src, unsigned long n) { memcpy(dst, src, n + 20); }

// A step past 1 can skip a != limit, so it bounds nothing.
int strided(int *a, int n) {
  int s = 0;
  for (int i = 0; i != n; i += 2) s += a[i];
  return s;
}

// n + 1 is indexed, so n stays one below the storage size; the looser loop limit folds away.
int twice(int *a, int n) {
  int s = a[n + 1];
  for (int i = 0; i < n; i++) s += a[i];
  return s;
}

// A loop condition is evaluated once per iteration, so its access is guarded in place.
int scan(int *a, int n) {
  int i = n;
  while (a[n] != 0 && i > 0) i--;
  return i;
}

// The right of && runs only when the left holds, so its access is guarded in place.
int gated(int *a, int ok, int n) { return ok && a[n]; }

// Only the chosen arm of ?: runs; a guard ahead of the statement would prune the other.
int chosen(int *a, int n) { return n < 2 ? a[n] : 0; }

// An if condition always runs, so its access is guarded ahead of the if.
int tested(int *a, int n) {
  if (a[n] > 0) return 1;
  return 0;
}

// An unbraced body runs only when its condition holds.
int unbraced(int *a, int c, int n) {
  if (c) return a[n];
  return 0;
}

int helper(int v);
char *name(const char *s);

// An access inside a havocked call's arguments is erased with the call, so it gets no guard.
int consumed(int *a, int n) { return helper(a[n]); }

// Nor does one inside a havocked pointer return, whose call becomes hoisted storage.
char *hoisted(const char **names, int n) { return name(names[n - 1]); }

#define AT(p, i) p[i]

// An access whose expression is spelled in a macro is left unguarded.
int wrapped(int *a, int n) { return AT(a, n); }

void note(int v);

// A loop havocking leaves empty is pruned, and its access with it.
int pruned(int *a, int n) {
  for (int i = 0; i < 4; i++) note(a[n]);
  return 0;
}

// So is a statement that only reads beside a havocked call.
int vacuous(int *a, int n) {
  a[n] + helper(n);
  return 0;
}
