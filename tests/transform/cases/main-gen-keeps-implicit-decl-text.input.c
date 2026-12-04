int helper(int x) { return x; }

// With log_t unknown, `log_t *log;` makes Sema implicitly declare the library
// function log() at that spot. That declaration has no text of its own, so
// the body must come through intact.
int f(int x) {
  log_t *log;
  return helper(x);
}
