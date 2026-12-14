struct item {
  int id;
};

struct point {
  int x;
  int y;
};

struct item *find(int id);
char *name_of(int id);
struct point make_point(void);

#define FIND(id) find(id)
#define FIRST_ID(id) (find(id)->id)

/* Each call gets its own helper; the comment stays with its function. */
int via_macros(int id) {
  struct item *it = FIND(id);
  return it->id + FIRST_ID(id + 1);
}

int discarded_and_pruned(int id) {
  find(id);
  while (name_of(id)[0] == 'x') {
  }
  return id;
}

int stripped_with_its_caller(int id) {
  struct item *it = find(id);
  make_point();
  return it->id;
}

int block_scope_type(void) {
  struct local {
    int v;
  };
  struct local *get_local(void);
  return get_local()->v;
}

int main(int argc, char **argv) {
  char *n = name_of(argc + (argv[0] != 0));
  return n[0];
}
