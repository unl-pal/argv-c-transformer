// Under clampUnlinked=none.
int walk(int *a, int n, int k) {
  int s = 0;
  while (n-- > 0) s += *a++;
  return s + k;
}

int scaled(int *a, int n, int k) { return a[n * 2] + k; }

int partial(int *a, int n, int k) {
  int *b = a + 1;
  return a[n] + b[0] + k;
}
