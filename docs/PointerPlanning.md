# Pointer Planning: Shapes, Backing, and User Guidance

Status: **design notes, nothing implemented.** Today a recursive type
(`struct node { struct node *next; }`) is never viable at any finite
`havocPointerDepth`, so any function taking one is not harnessed. This note
surveys the prior work on the problem, lays out the design dimensions, and
proposes how a user could steer data-structure construction without writing a
spec per type.

## The problem

The transform harnesses each function in isolation, so it has to invent the
heap a real caller would have handed it. For non-recursive pointees that is
solved (`planPointer` / `renderPointerStorage`, bounded by depth). For
recursive pointees it is not, and depth is the wrong tool: a list of nondet
length is not a tree of depth k, and expanding the type statically either
drops the function (current behaviour) or plants a NULL the input never had.

The questions any answer has to settle:

- **Termination** — how does a chain end: NULL, back at the head, at a
  sentinel?
- **Linkage** — singly, doubly (`n->next->prev == n`), k-ary tree, tree with
  parent pointers?
- **Sharing** — may two pointers reach the same node (DAGs, aliased params)?
- **Backing** — stack, static pool, or per-node `malloc`?
- **Size** — bounded, unbounded, or exact?

## Prior work

Three communities have each solved part of this. None generates a standalone
verification harness from a function's own pointer usage; the combination
appears to be open.

### Harness generators for verifiers

**CBMC `goto-harness`** is the closest relative. Its function-call harness
builds nondet inputs from parameter types, and its knobs line up with ours:

| goto-harness | argv-c |
|---|---|
| `--max-nondet-tree-depth` | `havocPointerDepth` |
| `--min-null-tree-depth` | (none: NULL only with evidence) |
| `--treat-pointer-as-array`, `--associated-array-size p:n` | IndexUsage |
| `--treat-pointer-as-cstring` | `PointerShape::CString` |

Its answer to recursion is "NULL or fresh, up to depth k": a tree of nondet
size, no sharing, no cycles. The NULL there is a nondet *choice*, which argv-c
has deliberately refused to plant without evidence.

**AWS's CBMC proofs** (s2n, FreeRTOS, aws-c-common) show what people do when
goto-harness is not enough: hand-written `ensure_allocated_list()` /
`is_valid_list()` pairs per data structure. That is the manual work to avoid,
and also a catalogue of the shapes real code needs.

**SV-COMP's heap tasks** (`list-ext*`, `forester-heap`, `heap-manipulation`)
build structures with a nondet loop:

```c
struct node *h = 0;
while (__VERIFIER_nondet_int()) {
    struct node *n = malloc(sizeof *n);
    n->next = h;
    h = n;
}
```

Unbounded size, no depth bound, and verifiers already handle it. **This is the
idiom that makes recursive types viable**: emit a builder loop instead of
expanding the type.

### Lazy initialization and under-constrained symbolic execution

- **Khurshid, Păsăreanu, Visser (TACAS'03)** — on first dereference of a
  symbolic pointer, branch: NULL, fresh object, or *alias of each existing
  object*. The alias branch is what yields cycles and sharing.
- **CUTE (Sen et al.)** — the same for C, with pointer constraints `p == NULL`
  and `p == q`.
- **UC-KLEE (Ramos & Engler)** — function-at-a-time C analysis, our setting.
  Builds the harness from the type, but always uses fresh objects, so inputs
  are trees: no aliasing, no cycles. Most later work makes the same
  simplification.
- **Korat / TestEra / LISSA** — bounded-exhaustive generation filtered by a
  `repOK` invariant. The lesson: plain lazy initialization produces many
  structurally invalid inputs (a `prev` that does not point back). Shape
  constraints have to come from somewhere.

### Static shape analysis and separation logic

- **TVLA** (Sagiv, Reps, Wilhelm) — three-valued-logic shape analysis.
  Powerful, heavyweight.
- **Bi-abduction** (Calcagno, Distefano, O'Hearn, Yang; Abductor → Infer) —
  infers each procedure's *footprint precondition* (`list(x) * list(y)`) from
  its body alone. Conceptually this is exactly our question: *what heap must
  this function be handed?* Compositional and per-function, like the
  transform. **S2** (Le et al.) extends it to infer the inductive predicates
  themselves.
- **Predator / Forester** (Brno, both SV-COMP MemSafety competitors) —
  Predator's symbolic memory graphs abstract singly/doubly linked list
  segments (SLS/DLS, nested). A ready-made vocabulary of **the shapes
  verifiers can actually reason about**, which bounds which shapes are worth
  emitting.
- **Shrinker (2025)** — verifies C traversals but assumes disjoint acyclic
  (tree) inputs and rejects unions and function pointers. Same simplification
  again.
- **Dynamic data-structure identification** (DSI/DSIbin, MemPick, ARTISTE) —
  classifies lists, trees, cyclic and doubly linked structures from
  pointer-access patterns. The taxonomy carries over even though we are static.

## What this implies for argv-c

1. **Shape is a property of a precondition, not a type.** The same
   `struct node` can be a NULL-terminated list to `list_len(h)` and a circular
   list to `ring_next(h)`. Inference keys on `(function, param, access path)`,
   with a per-type default beneath it — the bi-abduction view, and the same
   granularity IndexUsage already uses.
2. **"No NULL without evidence" is the footprint idea.** NULL termination is
   legitimate exactly when the body tests for it: `for (p = h; p; p = p->next)`,
   `if (!n->left)`. That is evidence in the same sense a constant index is
   evidence to IndexUsage. A struct the function never walks beyond one level
   stays depth-bounded, as today.
3. **Recursion needs a loop, not more depth.** A builder loop (or recursive
   builder for trees) with nondet length makes recursive types viable without
   a new bound; the verifier's loop handling does the rest.

## Design dimensions

| Dimension | Options | Decided by |
|---|---|---|
| **Termination** | NULL-terminated · circular to head · sentinel · fixed length, no NULL | loop guard: `p != NULL` vs `p != head` vs `p != sentinel` |
| **Linkage** | singly · doubly (back-links maintained) · k-ary tree · tree with parent | which self-typed fields the body uses together |
| **Sharing** | none · DAG · aliasing across params | none by default; opt-in only (aliasing explodes the space) |
| **Backing** | stack pool `T pool[K]` · `static` pool · per-node `malloc` | body frees/reallocs nodes → heap (same rule as freed havocked returns); else pool |
| **Size** | nondet `len <= __HAVOC_LIST_MAX` · unbounded nondet loop (heap only) · exact | pools are bounded by construction |
| **Payload** | existing `PointerPlan` per node (CStrings, nested arrays, depth) | already handled; the shape layer owns only the recursive edges |

### Pool backing

The middle option deserves attention. A pool:

```c
struct node __pool0[__HAVOC_LIST_MAX];
__VERIFIER_nondet_memory(__pool0, sizeof __pool0);
unsigned __len0 = __VERIFIER_nondet_uint();
if (__len0 < 1 || __len0 > __HAVOC_LIST_MAX) abort();
for (unsigned i = 0; i + 1 < __len0; i++) __pool0[i].next = &__pool0[i + 1];
__pool0[__len0 - 1].next = 0;              /* or &__pool0[0] for circular */
```

makes NULL-terminated, circular and doubly linked shapes a line or two each,
carries no `free` obligation (so memcleanup properties are not tripped), and
stays retunable through a `__HAVOC_*` macro. Heap backing is only needed when
the body frees nodes, which the existing ownership rule already detects.
Whether a non-empty minimum or `len == 0 → head = 0` is allowed is itself a
termination question: an empty list is a NULL head, which needs the same
evidence as NULL termination.

## User guidance

Layered like header closure: inference supplies the default, overrides
correct it, and the current behaviour (not harnessed) is the fallback.

1. **Infer (ShapeUsage, a sibling of IndexUsage).** Recognise a small
   catalogue of traversal patterns — NULL-guarded walk, head-guarded walk,
   `prev`/`next` pairs, recursion on two self-typed fields, parent writes,
   node frees — and map each to a row of the table above. Nothing recognised:
   not harnessed, never guessed.
2. **Report.** Emit a sidecar per run (e.g. `shapes.ini`) listing
   `function:param.path → shape (evidence: file:line)`. The user reviews a
   suggestion instead of authoring a spec; this is the main lever for low
   manual effort.
3. **Override, at two levels**, and accept an edited `shapes.ini` back as
   config so the loop closes:

   ```ini
   [Shape Defaults]              ; per type
   struct node.next = list(null)
   struct tree.left,right = tree
   [Shape Overrides]             ; per precondition
   ring_next:h = list(cyclic)
   dl_remove:n = dlist(null), backing=heap
   ```

4. **Variant fan-out (optional).** When evidence is ambiguous, emit one
   benchmark per plausible shape as separate tasks rather than pick one — more
   benchmarks, each with a precise precondition.

All of this respects the existing rules: no NULL without evidence, no sharing
unless asked for, heap only when ownership demands it.

## Corpus survey (2026-12-01)

A syntactic survey (tree-sitter via `ast-grep`, plus regex classification of
bodies) over the validation corpus `repos/` (271 owners, 22.5k `.c`, 29k
`.h`). Struct types are resolved per repo through typedefs; a struct is
*recursive* if it reaches itself through pointer fields (directly or
mutually). Params counted are pointers to a recursive struct, to a
*container* (a struct holding a pointer to a recursive struct, e.g.
`struct list { node *head; }`), or to a struct *embedding* a recursive one
(intrusive `list_head`). Duplicates (vendored copies) are removed by body hash.

### Headline

**44,733 of 174,824 distinct function bodies (25.6%) take at least one such
param.** All are non-viable today at `havocPointerDepth >= 1`: the bound check
in `addField` rejects any pointer field at the last level, so at depth 1 *any*
record with a pointer field fails, and a recursive one fails at every depth.
(Other filter gates still apply, so this is an upper bound on what recursive
support alone would recover, not a yield prediction.)

### What the bodies actually do

Per function, taking the most demanding use across its recursive params:

| Need | Functions | Share | Meaning |
|---|---|---|---|
| payload-only | 28,747 | 64.3% | touches the struct, never a recursive edge |
| shallow | 7,154 | 16.0% | follows a recursive edge a fixed number of hops, no loop |
| embedded-only | 6,096 | 13.6% | recursive only via an embedded member it never uses |
| unused | 1,068 | 2.4% | param never referenced |
| **loop walk** | **1,179** | **2.6%** | `p = p->next` (or temp/`**` equivalent) in a loop |
| recursion | 255 | 0.6% | recursive call on `p->next` / `p->left, p->right` / `p->child[i]` |
| queue-macro walk | 234 | 0.5% | `TAILQ_FOREACH`, `QTAILQ_FOREACH`, `list_for_each_entry`, … (5 repos, mostly qemu) |

For the non-looping params, the longest `->` chain from the param is 0 hops
for 41.7%, 1 for 48.3%, 2 for 9.2%, and 3+ for 0.7%. **The body's footprint is
almost always 2 hops or fewer, while the type closure is infinite.**

Loop walks by guard (params, over 69 repos):

| Guard | Params | Example |
|---|---|---|
| NULL (`p`, `p != NULL`, `a && b`, `p->next`) | ~1,015 | `pbuf_clen`, `dnscache_ai_has_family` |
| to the param/head (circular) | ~42 | `for (n = head->next; n != head; …)` |
| to another node (segment) | ~10 | sqlite `pcacheCheckSynced`: `p != pCache->pSynced` |
| other / none | ~170 | count-bounded ring walks (`for (i < max) f = f->next`), circular do-while, membership search |

Among traversing functions: 22% NULL-check the param itself, 19% write a
recursive field (insert/unlink), 9% use two self-fields together (doubly
linked), 5% free nodes, 5% take a `T **` (pointer-to-link removal idiom).

### What the samples showed

Hand-checking ~40 random hits per bucket:

- **NULL-guarded walks and recursion are classified accurately.** These are
  the textbook shapes (`ft_lstmap`, lwIP `pbuf_clen`, curl
  `Curl_addrinfo`, sqlite `exprTableUsage`, grpc AVL `add`).
- **Recursion collapses under the current transform.** The recursive call is
  to an in-file function, so it is havocked: `ht_delete_entry_chain(o,
  first->next)` leaves only `first->next != NULL` behind. Recursion-driven
  shapes (nearly all trees) only start to matter when interprocedural analysis
  lands.
- **"Cyclic" guards are three different things:** a true circular sentinel
  list (`alperakcan/list.c`, `cs111 print_list`), a list segment ending at a
  node held elsewhere (sqlite pcache), and a *membership search*, where the
  param is a needle looked up in a list reached through another pointer
  (`dwm detach`: `*tc != c` over `c->mon->clients`; ffserver `remove_stream`
  over a global). The last is a sharing precondition — the node is in that
  list — the shape the "no sharing by default" rule excludes.
- **Context objects dominate the payload-only bucket.** `Curl_easy`,
  `lua_State`, `duk_hthread`, `BlockDriverState`, `AVCodecContext` are
  recursive only through distant mutual pointers (`data->conn->data`). Bodies
  read a field or two and pass the pointer on.
- Classifier limits: accessors hidden in non-queue macros
  (`DUK_ASSERT_CTX_VALID`) are invisible, so payload-only is slightly
  overcounted; aliasing through casts and `container_of` is not tracked.

### What this changes

The data reorders the plan. Shape inference is the smaller problem:

1. **Footprint-driven planning comes first.** ~97% of affected functions
   never loop over a recursive edge, and need at most two hops. Plan storage
   only for the access paths the body dereferences (the bi-abduction footprint,
   in its simplest syntactic form) and stop there. That makes recursion
   irrelevant for these functions, and also helps non-recursive structs that
   fail the depth bound today. The open question is what an *unplanned* pointer
   field holds:
   - **nondet bytes** (what depth 0 already does), sound only if no path through
     it is dereferenced — including by library calls, `&p->f` escapes and casts,
     which must count as dereferences;
   - **fold back** to an already-planned node of the same type (a self-loop or
     back to the root), which keeps "no raw nondet pointer" but plants a cycle a
     walker would spin on — acceptable only because the body provably does not
     walk it.
2. **NULL-terminated singly linked loop walks are the one shape worth inferring
   now.** About 1,200 functions across 60 repos. Pool backing covers them: only
   5% free nodes, so heap backing is the exception. Container heads (`list->head`)
   are a quarter of these and must be handled from the start.
3. **Queue macros** (`TAILQ`/`QTAILQ`) are a few hundred functions concentrated in
   a handful of repos; a per-macro-family recogniser (circular, with the
   `tqh_last` pointer-to-pointer) is a contained follow-up.
4. **Circular, segment and membership shapes are rare** (under 100 combined)
   and should come in through config overrides, not inference.
5. **Trees wait for interprocedural analysis**, since the transform havocs away
   the recursion that walks them.

## Open questions

- Intrusive lists (`struct list_head` embedded in a payload, reached through
  `container_of`) are recursive through a *member* type, not the payload type.
  Does the pool model extend, or are they a separate shape?
- Footprint planning: nondet bytes or fold-back for unplanned pointer fields,
  and what counts as a dereference (library calls, address-of, casts) so that
  the analysis stays conservative.
- Count-bounded walks (`for (i = 0; i < max; i++) f = f->next`) need no NULL at
  all: a fixed-length chain whose length links to `max`, the list analogue of
  IndexUsage's index bound.
- Membership preconditions (`c` is in `c->mon->clients`) are the first real
  case for opt-in sharing; worth deciding whether the pool model can express
  "this param is element *i* of that list".

## References

- Khurshid, Păsăreanu, Visser. *Generalized Symbolic Execution for Model
  Checking and Testing.* TACAS 2003.
- Sen, Marinov, Agha. *CUTE: A Concolic Unit Testing Engine for C.* FSE 2005.
- Ramos, Engler. *Under-Constrained Symbolic Execution: Correctness Checking
  for Real Code.* USENIX Security 2015.
- Boyapati, Khurshid, Marinov. *Korat: Automated Testing Based on Java
  Predicates.* ISSTA 2002.
- Sagiv, Reps, Wilhelm. *Parametric Shape Analysis via 3-Valued Logic.*
  TOPLAS 2002.
- Calcagno, Distefano, O'Hearn, Yang. *Compositional Shape Analysis by means
  of Bi-Abduction.* JACM 2011.
- Le, Gherghina, Qin, Chin. *Shape Analysis via Second-Order Bi-Abduction.*
  CAV 2014.
- Dudka, Peringer, Vojnar. *Predator: A Practical Tool for Checking
  Manipulation of Dynamic Data Structures Using Separation Logic.* CAV 2011.
- Holík, Lengál, Rogalewicz, Šimáček, Vojnar. *Fully Automated Shape Analysis
  Based on Forest Automata.* CAV 2013.
- *Automated Verification of Monotonic Data Structure Traversals in C*
  (Shrinker). arXiv:2505.18818, 2025.
- CBMC `goto-harness` documentation (cprover.org / diffblue/cbmc
  `doc/man/goto-harness.1`).
