#include <stdlib.h>

struct Buf {
  int len;
  int cap;
};

struct Holder {
  struct Buf *buf;
};

struct Buf *make_buf(void);
char *make_str(void);
void *make_block(void);

// Freed through the variable it initializes.
int plain(void) {
  struct Buf *b = make_buf();
  int n = b->len;
  free(b);
  return n;
}

// Assigned inside a condition, freed later.
int in_condition(void) {
  char *s;
  if (!(s = make_str())) return -1;
  int c = s[0];
  free(s);
  return c;
}

// Stored in a struct field and freed through it.
int field(void) {
  struct Holder h;
  h.buf = make_buf();
  int n = h.buf->len;
  free(h.buf);
  return n;
}

// The same through a pointer to the struct.
int field_arrow(struct Holder *h) {
  h->buf = make_buf();
  int n = h->buf->len;
  free(h->buf);
  return n;
}

// Freed through a local copy.
int alias(void) {
  void *p = make_block();
  unsigned char *q = p;
  int c = q[0];
  free(q);
  return c;
}

// Grown with realloc.
int grow(int n) {
  char *s = make_str();
  s = realloc(s, n + 1);
  int c = s[0];
  free(s);
  return c;
}

// Freed through a chain of copies.
int alias_chain(void) {
  void *p = make_block();
  void *q;
  unsigned char *r;
  q = p;
  r = q;
  int c = r[0];
  free(r);
  return c;
}

// Copied into a struct field and freed through it.
int alias_field(void) {
  struct Holder h;
  struct Buf *b = make_buf();
  h.buf = b;
  int n = h.buf->len;
  free(h.buf);
  return n;
}

// Initialized to NULL before the result is stored.
int null_first(int flag) {
  char *s = NULL;
  if (flag) s = make_str();
  int c = s ? s[0] : 0;
  free(s);
  return c;
}

// Two havocked calls stored in one variable: each is decided on its own.
int restored(void) {
  char *s = make_str();
  int c = s[0];
  s = make_str();
  c += s[0];
  free(s);
  return c;
}

// Known gap: overwritten before the free, so the result never reaches it and its heap
// storage leaks. Needs reaching definitions to keep on the stack.
int alias_overwritten(void) {
  char *s = make_str();
  char *t = s;
  int c = t[0];
  t = malloc(4);
  free(t);
  return c;
}

// Known gap, as above, through the result's own variable.
int target_overwritten(void) {
  char *s = make_str();
  int c = s[0];
  s = malloc(4);
  free(s);
  return c;
}
