int g;
void helper(void);

void untouched(int x) {
  for (int i = 0; i < 1000; i++);
  if (x > 3) {}
  while (x > 5) {}
  g = x;
}

void hollowed(int x) {
  for (int i = 0; i < x; i++) helper();
  if (x > 3) { helper(); }
  g = x;
}
