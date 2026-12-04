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

// A constant raise shifts the link, so n stays one further below the storage size.
int raised(int *a, int n) {
  n++;
  return a[n];
}

// Moving a pointer by a constant shifts every index into it.
int moved(int *a, int n) {
  a += 2;
  return a[n] + a[9];
}

// A raise in a loop has no constant total, so the link is dropped.
int looped(int *a, int n) {
  while (a[0] > n) n++;
  return a[n];
}

// Shifting, masking or a remainder never raises a non-negative integer, so the link stays.
int shifted(int *a, int n) {
  n >>= 1;
  n &= 0xff;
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

// A fortified call's object size is the destination's capacity, not a length (macOS's memcpy).
void fortified(char *src, int n) {
  char buf[16];
  __builtin___memcpy_chk(buf, src, n, __builtin_object_size(buf, 0));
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

// A constant byte length grows typed storage to the elements it covers, and opaque storage to
// the bytes.
void clear(int *a, void *b) {
  memset(a, 0, 100);
  memset(b, 0, 200);
}

// Either arm of a conditional index may run, so the larger one sizes the storage.
int either(int *a, int c) { return a[c ? 50 : 0]; }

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

// A local that only ever copies the pointer is followed as the pointer.
int alias_sum(int *a, int n) {
  int *p;
  p = a;
  int *q = p;
  int s = 0;
  for (int i = 0; i < n; i++) s += q[i];
  return s;
}

// A call Clang couldn't resolve has no prototype, so n is no length.
int unresolved(char *s, int n) { return measure(s, n, UNDEFINED_FLAG); }

// Stepping an alias shifts the param it copies.
int alias_step(int *a, int n) {
  int *q = a;
  q++;
  return q[n];
}
