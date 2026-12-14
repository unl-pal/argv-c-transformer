struct value {
  int type;
};

struct value *tail(struct value *v);

int walk(struct value *a) {
  while (a->type == 1) {
    if (a->type) {
      a = tail(a);
    }
  }
  return a->type;
}
