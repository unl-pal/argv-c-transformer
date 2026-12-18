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

// Stored in a struct field through a pointer, and freed through it.
int field_arrow(struct Holder *h) {
  h->buf = make_buf();
  int n = h->buf->len;
  free(h->buf);
  return n;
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

// Freed without ever being stored.
void direct(void) { free(make_str()); }

// Stored in and freed through an array element.
int element(void) {
  char *rows[2];
  rows[0] = make_str();
  int c = rows[0][0];
  free(rows[0]);
  return c;
}

// Stored through an out-pointer, freed through it.
int through_deref(char **out) {
  *out = make_str();
  int c = (*out)[0];
  free(*out);
  return c;
}
