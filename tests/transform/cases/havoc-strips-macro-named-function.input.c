struct pair { int a; int b; };
struct pair make(int n);

/* Only the name is spelled by a macro; the body is ordinary text. The
 * aggregate-returning call can't be havocked, so the body is stripped like
 * any other function's rather than shipped still calling `make`, whose
 * prototype goes once nothing calls it. `hook` keeps the declaration. */
#define API(name) api_##name
int API(first)(int n) {
  struct pair p = make(n);
  return p.a;
}

int (*hook)(int) = API(first);

int keep(int n) { return n + 1; }
