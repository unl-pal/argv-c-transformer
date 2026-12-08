# Flow Analysis for Index Usage and Heap Awareness

Notes, untracked. Both analyses are flow-insensitive today: they ask whether something
happens *anywhere* in a function, not whether it happens *on the way to* the access or
free in question. A small intraprocedural analysis over `clang::CFG` would answer the
second question, and most of the infrastructure is already linked.

## Where Flow-Insensitivity Costs Fidelity

**Index usage** (`IndexUsage.cpp`)

- **Raised integers drop their links.** A single write that raises `n` anywhere drops every
  link `n` has, even when the write comes after every access. In the 256-repo filtered corpus
  (2026-12-07, #105), 312 of 4,932 linked integers (6.3%) were dropped this way. In 122
  functions that was the only reason the function was inconclusive. Treating `>>=`, `&=`
  and `%=` as lowering recovered 69 of them. Breakdown of the 312:

  | Cause | Count |
  |---|---|
  | `n = <expr without n>` (often a guard: `if (row >= lines) row = lines - 1;`) | 91 |
  | Straight-line, other (`n >>= 1`, `n = f(n)`, `n += m`) | 78 |
  | Inside a loop, other | 68 |
  | Inside a loop, `n++` / `n += c` | 26 |
  | Straight-line but under an `if` | 22 |
  | Raised only after every access | 16 |
  | `&n` | 8 |
  | Straight-line and invertible | 3 |

- **Guards are ignored.** `n < 2 ? a[n] : 0` still clamps `n` against `a`'s storage. This is
  a Caller Assumptions row: it over-constrains and never plants a bug, but it hides every
  path where `n` is out of range.
- **Locals are bounded by every value ever assigned to them** (index-bounds), not by the
  values that reach the access.
- **Reaching is syntactic.** It looks at what immediately contains each use of an integer,
  so `int k = n; ... p[k]` only connects `n` to `p` because index-bounds bounds `k` by its
  assignments.

**Heap awareness** (`HavocCallsVisitor::resultIsFreed`, `ValueFlow.hpp`)

- Heap storage is chosen when anything the result is ever copied into is freed. That
  plants a leak whenever the result can't actually reach the free:
  `q = p; q = other; free(q);`. Design.md already names reaching definitions over
  `clang::CFG` as the fix.

## What Is Already Available

`libclang-cpp`, which is already in `LLVM_LIBS`, exports all of these, so no new dependency
is needed:

- `clang::CFG::buildCFG`: basic blocks with edges. It handles `goto`, `switch`, `break`,
  short-circuit `&&`/`||` and `?:`, which the hand-written parent walks only approximate.
- `clang::LiveVariables` and `clang::AnalysisDeclContext` (for CFG construction options).
- `clang::dataflow::*`, a full framework (lattice, transfer functions, solver) used by
  clang-tidy's unchecked-optional-access check. Its value model is built around storage
  locations and boolean formulas with a SAT solver, and it has no integer ranges. For the
  domains below, a hand-written worklist over the CFG is likely simpler than adapting it.

## Option A: Reaching Definitions

For each use of a variable, the set of definitions that can reach it: the parameter's entry
value, an initializer, an assignment. This is the classic gen/kill problem, a forward "may"
analysis solved with a worklist over CFG blocks. It is roughly 150 lines.

**What it buys:**

- **Index usage.** At `p[n]`, if only `n`'s entry definition reaches the access, the link
  holds no matter what happens elsewhere. That fixes "raised only after every access" and
  raises on branches that never reach the access. If the reaching definition is
  `n = n₀ + c`, substitution gives the bound directly (the 3 invertible cases, plus any
  `+=` chains). Locals get bounded by the definitions that reach the access.
- **Heap.** Use heap exactly when a definition from the havocked call reaches the argument
  of `free`/`realloc`, through copies. That removes the planted leak.

**What it doesn't buy:** loops that raise `n` (94 of the 312) and guards.

## Option B: Ranges with Branch Refinement

The abstract state maps each integer variable to `[lo, hi]`. Each end is a constant or
`param + c`, which is today's `Term`.

- Assignments and compound operators transform the range.
- A condition narrows it on each outgoing edge. After `if (n >= K) return;`, `n < K` holds
  on the fall-through edge.
- Widening at loop heads keeps the analysis finite.

**What it buys, beyond Option A:**

- **Guards.** At `n < 2 ? a[n] : 0`, the true edge has `n ≤ 1`, so the access needs 2
  elements and `n` needs no clamp. `if (row >= lines) row = lines - 1;` bounds `row` instead
  of dropping its link. This would let the guard row in Caller Assumptions go away.
- **Loop bounds become one mechanism.** `inductionBound`, `loopBound`, `assignedUpper` and
  down-loops all turn into "the range of `i` at this site". Today each is a separate
  pattern match.

**What it still doesn't buy:** `while (...) p[n++]`. Widening sends `n` to +∞ unless the
loop condition relates `n` to something bounded, which needs a relational domain
(octagons, or `n - i ≤ c` facts). That is well past "simple"; leave it to the fallback.

It is roughly 300–500 lines with a hand-written solver. Most of the work is the transfer
functions for comparisons and the arithmetic `upper()` already handles.

## How It Would Slot In

- **Shared facts.** One `FlowFacts` per harnessed function, built once, alongside or in
  place of `ValueFlow.hpp`'s store collection. Index usage queries "range of `v` at
  statement `s`". Heap awareness queries "does a definition from call `c` reach this
  `free` argument".
- **The hook already exists.** `upper(E, site)` already threads the access site through.
  Replace the `DeclRefExpr` case's `inductionBound` / `assignedUpper` with a lookup at
  `site`.
- **What stays syntactic:** escape checks (what a pointer use is) and library-call length
  matching. Those are questions about shape, not flow.
- **Havocked calls.** The CFG is built from the original AST, but havocked calls are
  replaced in the output. Treat their results as unknown and assume they write no locals
  except through `&`. That is already the intraprocedural contract.
- **Direction of error.** Both analyses must over-approximate what can reach (a "may"
  analysis). A missed definition means a clamp that's too loose (planted bug) or stack
  storage that gets freed (invalid free). An extra one only means a dropped link or a
  heap leak, both of which are today's behaviour.
- **Cost.** Building one CFG per harnessed function is what clang does for every
  `-Wsometimes-uninitialized` diagnostic, so it should be negligible next to parsing.

## Suggested Order

1. **Reaching definitions**, shared by both analyses. It fixes the heap planted leak, the
   raise-order drops and the local bounds. Measure with the same instrumentation as the
   raise survey: an env-var TSV from `analyzeIndexUsage`, run over
   the filtered corpus. As of 2026-12-07 that corpus is at
   `/tmp/claude-1000/-home-nat-Repos-argv-c-transformer/6ca99b32-0b40-44ba-8f1c-07b7cd9ac8d9/scratchpad/survey/repos-filtered`,
   which is temporary.
2. **Edge refinement into ranges.** This is probably the larger fidelity win, because it
   removes the guard assumption. It isn't measured yet. A syntactic count of accesses
   inside a branch whose condition compares the index integer would size it before
   building anything.
3. **Relational or loop-aware bounds** only if the numbers after step 2 justify it.
