struct box {
  int n;
  char *name;
};

struct flat {
  int a;
  int b;
};

void fill_ptr(int **out);
void fill_box(struct box *b);
void fill_flat(struct flat *f);
void fill_names(char *names[4]);
int count_names(const char *const *names);

int via_address(void) {
  int *p;
  fill_ptr(&p);
  return *p;
}

int via_record(void) {
  struct box b;
  fill_box(&b);
  return b.name[0];
}

int via_array(void) {
  char *names[4];
  fill_names(names);
  return names[0][0];
}

int keeps_flat_record(void) {
  struct flat f = {0, 0};
  fill_flat(&f);
  return f.a;
}

int keeps_const_array(void) {
  const char *const names[2] = {"a", "b"};
  return count_names(names);
}
