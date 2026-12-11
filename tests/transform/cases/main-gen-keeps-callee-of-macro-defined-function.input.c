void log_step(void);

/* Collapses to no-ops, so it is discarded and its body stripped. */
static void notify(int v) {
  if (v)
    log_step();
}

/* The call spells its callee through a macro argument, so it can't be
 * havocked: `run` is discarded with its body intact, still calling `notify`,
 * whose declaration must therefore stay. */
#define GEN(name, cb) static void name(int v) { cb(v); }
GEN(run, notify)

int keep(int n) { return n + 1; }
