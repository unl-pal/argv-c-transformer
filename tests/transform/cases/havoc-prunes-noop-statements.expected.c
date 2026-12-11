#define __HAVOC_ARGC_MIN 1
#define __HAVOC_ARGC_MAX 4
#define __HAVOC_STR_MAX 16
#define __HAVOC_BLOCK_MAX 128
#define __HAVOC_ARRAY_ELEMS 8
#include "argv_c_harness.h"




/* if/else, while, and for whose bodies are only dropped void calls, with
 * side-effect-free conditions: pruned entirely. The for loop's `i++`
 * mutates a variable declared in its own init clause, which dies with the
 * loop, so it does not count as an observable side effect. */
int busy(int n) {
  
  
  
  return n;
}

/* The increment targets a variable declared outside the loop, observed
 * after it: a real side effect, so the loop is kept. */
int outer_counter(int n) {
  int i = 0;
  for (; i < n; i++)
    ;
  return i;
}

/* Body collapses entirely to no-ops: stripped to `;` and not harnessed. */


/* Vacuous, but its text holds the #ifdef and #else of a conditional whose
 * #endif lies outside it: erasing it would orphan the #endif, so it stays. */
int conditional(int n) {
  if (n > 2)
#ifdef VERBOSE
    log_step();
#else
    ;
#endif
  return n;
}

int main(void) {
  {
    busy(__VERIFIER_nondet_int());
  }
  {
    outer_counter(__VERIFIER_nondet_int());
  }
  {
    conditional(__VERIFIER_nondet_int());
  }
  if (0) reach_error();
  return 0;
}
