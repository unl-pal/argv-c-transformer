/* Walks to the NULL sentinel, as with argv, environ or a header list. */
int count_until_null(char **headers) {
  int count = 0;
  for (char **p = headers; *p; ++p)
    count++;
  return count;
}

/* Bounded by its count, so it never reaches the NULL past the counted elements. */
int count_by_length(char **items, int n) {
  int total = 0;
  for (int i = 0; i < n; i++)
    total += items[i][0];
  return total;
}
