struct item {
  int id;
};

struct item *current(void);

// The havocked call is the first token of its statement, so its storage is
// inserted at the same location the call is replaced from.
void mark(int v) {
  current()->id = v;
}

int peek(void) {
  int r = 0;
  current()->id == 1 ? (r = 1) : 0;
  return r;
}
