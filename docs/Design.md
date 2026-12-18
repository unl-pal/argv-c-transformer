<!--
SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project

SPDX-License-Identifier: Apache-2.0
-->

# ArgV C Transformer - Design

This document is intended to describe the pipeline's design choices, the
trade-offs and roadblocks that motivated them, and what's explicitly unsupported.
For what the pipeline does and how to run it, see [`README.md`](../README.md).

Download, Filter, Transform, and Verify are four separate steps, not one
uniformly-configured pipeline: Download reads its own config
(`downloader.config`) and is never invoked by `argv-c`, while Filter,
Transform, and Verify share `settings.config` via `parsePipelineConfig`
(`src/common/include/ConfigParser.hpp`). See the [Tutorial](tutorial/Tutorial.md)
for a worked example of all four on a toy repo.

```mermaid
flowchart LR
    subgraph inputs[" "]
        CSV[/"repos.csv<br/>(GitHub repo index)"/]
        CFG[/"settings.config"/]
    end

    DL["Download<br/><code>scripts/downloader.py</code>"]
    FI["Filter<br/><code>build/filter</code>"]
    TR["Transform<br/><code>build/transform</code>"]
    VF["Verify<br/><code>build/verify</code>"]

    DB[("databaseDir<br/>cloned repos / raw .c files")]
    FD[("filterDir<br/>filtered .c files")]
    TD[("transformDir<br/>transformed .c files")]
    BM[("benchmarkDir<br/>.c + .yml + .i benchmarks")]

    CSV --> DL
    DL --> DB
    DB --> FI
    FI --> FD
    FD --> TR
    TR --> TD
    TD --> VF
    VF --> BM

    CFG -.-> FI
    CFG -.-> TR
    CFG -.-> VF
```

## Design Choices and Limitations

Terms used throughout:

- **Harness**: the generated `int main(void)`, which calls each surviving function once
  with synthesized arguments. It stands in for a caller the benchmark does not have.
- **Havoc**: replace something with an arbitrary value. A call to another function in the
  file is havocked into `__VERIFIER_nondet_<type>()`, SV-COMP's "any value of this type";
  a pointer is havocked into real storage filled with such values.
- **Viable**: a pointer type the pipeline can build storage for. A function with a
  non-viable parameter is not harnessed.
- **Strip**: reduce a function to its declaration by replacing its body with `;`.
- **Main file**: the `.c` file being processed, as opposed to anything it includes.

The sections run from what a benchmark is, through how values and pointers are
synthesized and what that assumes, to the supporting machinery and the known gaps.

### Intraprocedural by Design

Each function body is made self-contained: calls to other functions *in the same file*
are replaced with nondeterministic values (havocked). This means the benchmark exercises
each function in isolation; interprocedural reasoning is not tested. Library calls
(C stdlib, system headers) are kept because they have well-known semantics that verifiers
model directly.

### Body-Stripping vs Deletion

Removed functions are body-stripped to bare prototypes (`void f(int x);`), not deleted
entirely. This is intentional: the Transform step's `HavocCallsVisitor` needs the
callee's declaration to resolve its return type when replacing calls. Without the
prototype, the return type would be unknown and the havoc replacement couldn't determine
which `__VERIFIER_nondet_*` variant to use.

### Main Handling

`main` receives special treatment throughout the pipeline:

- **Filter**: subject to the same complexity/feature thresholds as any other function; a
  `main` that doesn't meet them gets body-stripped too. It's exempt only from the
  parameter-type gate, so its `argc`/`argv` pointer params never trigger removal on their
  own.
- **Transform**: renamed to `original_main` and called from a synthesized `main(void)`.
  For `main(int, char**)`, the pointer params have a well-defined contract (unlike an
  arbitrary `void *`), so we synthesize a realistic `argc`/`argv` using havocked C strings
  rather than skipping the function.
- **Verify**: the *generated* `main` is exempt from the threshold re-check (it's harness
  scaffolding, not benchmark content); `original_main` is subject to thresholds like any
  function, but no parameter gate is re-applied, so its `argc`/`argv` never trigger
  removal.
- The `argc` bound (default `1–4`) and `argv` string size (default `16` bytes) keep the
  verifier's state space bounded. They are emitted into each benchmark as the
  `__HAVOC_ARGC_MIN` / `__HAVOC_ARGC_MAX` / `__HAVOC_STR_MAX` macros rather than inlined
  as literals, so a generated benchmark can be retuned without rerunning the pipeline;
  the values come from `[Havoc Settings]` in the config, falling back to the constants in
  `src/common/include/HavocBounds.hpp`.
- `argc` has its own bound rather than sharing `havocArrayElems`, for the same reason
  any other integer is clamped to its pointers' element count: an integer is bounded by the
  storage it indexes, and argv's rows are sized `__HAVOC_ARGC_MAX × __HAVOC_STR_MAX`, not
  by the generic block size. The two also scale differently. An extra array element is
  usually one scalar, but an extra argument is a whole symbolic string, typically fed
  through `strcmp`/`getopt`/`atoi`. Tying them together would mean growing arrays to
  explore array-heavy code also grows every `main(argc, argv)` benchmark's argv. Besides,
  the right `argc` range follows from the program's CLI contract (how many arguments it
  expects), which has nothing to do with its data structures.
- Most programs reject unexpected argument counts early (`if (argc != 3) usage();`),
  so a loose `argcMax` usually costs little, because the extra values die on a short
  path. That changes for programs that check only a minimum, or that loop over every
  argument (`for (i = 1; i < argc; i++)` over files or `getopt` options). There, each
  extra argument is a full symbolic string the verifier has to parse.

### Supported Types

Only C builtin primitives have `__VERIFIER_nondet_*` equivalents. The full set (defined in
`VerifierNames.hpp`):

`_Bool`, `char`, `signed char`, `unsigned char`, `short`, `unsigned short`, `int`,
`unsigned int`, `long`, `unsigned long`, `long long`, `unsigned long long`, `float`,
`double`

An enum takes the nondet of its underlying integer type, and a typedef resolves to
whatever it names. Types outside this set (structs and unions by value) are
**unsupported for parameter synthesis**. Functions with any unsupported parameter type
cannot be called in the generated harness and have their bodies stripped during filtering.

Pointer parameters are the exception: they are synthesized by allocating a real block
rather than inventing an address, so they are supported whenever `planPointer`
(`src/common/include/HavocPolicy.hpp`) finds a viable plan for the pointee (see "Pointer
Shapes" and "Pointer Depth" below). A function taking a non-viable pointer is
body-stripped like any other. The filter gates on the same classifier the transform
uses, so a pointer-param function survives filtering exactly when the harness can call it.

### Pointer Shapes

`planPointer` classifies every pointer or constant-array parameter/return into one
`PointerShape` (`src/common/include/HavocPolicy.hpp`), and `renderPointerStorage` turns a
viable plan into real storage for both a parameter and a havocked return, so
the two call sites can't drift:

- **`CString`** : (`char*`/pointee is any character type) → `char b[__HAVOC_STR_MAX]`,
  filled and null-terminated in bounds by `__havoc_cstring_fill`.
- **`Array`** : a parameter spelled `T[N]`. `ParmVarDecl::getOriginalType()` preserves the
  pre-decay `ConstantArrayType`, so storage uses the declared bound `N` exactly rather than
  a generic size. A `char[N]` is classified `CString` and gets `N + 1` bytes, so the
  terminator the fill writes sits past the declared ones and all `N` stay nondet.
- **`Block`** : any other pointer to a sized type, no declared bound available →
  `T b[__HAVOC_ARRAY_ELEMS]`.
- **`Record`** : a struct/union pointee defined in the main file →
  `T b[__HAVOC_ARRAY_ELEMS]`. Pointers inside it are planned under "Pointer Depth" below.
- **`Opaque`** : `void*`, an incomplete type, or a record whose definition isn't in the
  main file → `unsigned char b[__HAVOC_BLOCK_MAX]`, cast to the declared pointer type.
- **`Function`** : never viable; no value can be synthesized for a function pointer.

Every shape besides `Function` gets filled storage, and its declared element count bounds
whatever indexing the callee does into it. With `havocFieldwise` (the default), typed
storage is filled with one typed `__VERIFIER_nondet_<type>()` per scalar element or field;
with it off, or at `havocPointerDepth=0`, the whole block is filled by
`__VERIFIER_nondet_memory`. `Opaque` storage, having no element type, is always
bulk-filled. A parameter's storage is on the stack; a havocked return's is static, or heap
for the freed pointer returns described under "Memory Tracking" below.

### Pointer Depth

`havocPointerDepth` (default 2) bounds how far pointers *inside* storage are initialized.
Each one (a `T **` element, a record's pointer field) gets storage of its own, one row per
parent element, assigned after the fill. A pointer past the bound makes the whole plan
non-viable rather than being set to `0`, which would plant a NULL dereference; recursive
types are therefore never viable. Function-pointer fields, pointers inside unions, `const`
pointer members and flexible array members are non-viable too. Depth 0 is the generic
model: typed, bulk-filled storage whose inner pointers stay nondet.

Storage whose elements are themselves pointers (a `char **`, at any level) has one more
element, set to `0`, past the counted ones (`nullTerminatePointerArrays`, default on).
It follows `argv[argc] == NULL`: code that walks to a NULL sentinel stops there, and code
bounded by a count never reaches it, because integer clamps and `storageElementCount`
count only the real elements. Without it every sentinel walk runs off the end, a bug no
caller honouring the convention could trigger; putting the NULL inside the counted
elements instead would plant a NULL dereference in every function that counts.

A struct or union tag first named inside a parameter list (`void f(struct Rect *r)`) has
*prototype scope*, invisible outside that declaration, so a harness cast to it would
name a distinct, incompatible type and fail to compile. `pointeeFwdDecl` detects this and
emits a file-scope forward declaration (`struct Rect;`), collected into a set shared by
`HavocCallsConsumer` (havocked pointer returns) and `MainGenConsumer` (harnessed pointer
parameters); `MainGenConsumer` writes the whole set into the file's prelude once every
call is known, since it runs last of the two. A repeated forward declaration is legal C
even when a full definition follows.

An anonymous struct or union with no typedef (`struct { int x; } *p`) has no name to
spell, and every shape needs one: the storage declaration (`T b[N]`) and the harness
cast both have to write the pointee's type. `isSpellable` checks for this, and an
unspellable pointer is not viable wherever it appears. As a parameter or return, it is
rejected at every depth, including 0, where the `Opaque` cast still has to name it. As a
pointer field (`struct Outer { struct { int x; } *inner; }`), it makes the enclosing
plan non-viable at any depth that would give `inner` storage. It is deliberately not
set to `0`: that would plant a NULL dereference the input never had, which is the same
reasoning that rejects a pointer past the depth bound. The restriction is only on
*naming* the pointee. A typedef'd anonymous record (`typedef struct { ... } S;`) is
spelled through its typedef and is fine, and so is an anonymous member embedded by value
(`struct { int *p; };` inside a record): it needs no storage of its own, and its pointer
fields are reached through the parent as `parent.p`.

### Index Usage

Storage sizes and integer clamps come from how the function body indexes memory, not
from parameter types or names. Each clamp is a caller assumption (see below).

- **Only accesses with a bound count.** An access whose base or index isn't understood is
  ignored rather than treated as a reason to distrust the rest; the clamps are best-effort,
  not a sound account of every access.
- **Constant indices grow storage.** `p[99]` gives `p` 100 elements, since any real
  caller must supply that much. A constant library length does the same, converted from
  bytes to elements (`memset(p, 0, 64)` gives an `int *p` 16), unless it is above 1 MiB,
  which is read as a "no limit" sentinel and ignored. Evidence never shrinks storage below
  the default, since an ignored access may reach further. `Opaque` storage is not grown.
- **An integer is clamped against what it indexes**: a pointer parameter's storage, or a
  constant-size array's length (`clampFixedArrays`). Only a library call's `size_t`
  arguments count as lengths. An index no value fits (`buf[n + 10]` into `char buf[4]`)
  is left unclamped, so the overflow stays visible.
- **Integers that index nothing stay unclamped**, and so does a bounding integer or pointer
  the body raises, steps or reassigns: its index no longer measures from the value `main`
  chose.
- Aliases (`T *q = p;`) and byte-view casts (`(unsigned char *)p`) are not followed, so
  their indices bound nothing.

### Caller Assumptions

Wherever the harness chooses a value, it picks one a caller honouring the function's
contract could pass. A bug that needs a caller outside that assumption is masked; the
harness never plants a bug no real caller could trigger, so every border leans toward
masking. A border that is a heuristic should be configurable; "none" in the last column
marks a candidate for a setting.

| Assumption | What it masks | Adjust |
|---|---|---|
| A pointer parameter is valid and non-NULL, and has storage of its own (no two parameters alias) | A NULL dereference of an unchecked parameter; bugs that need overlapping buffers | none |
| Storage holds `__HAVOC_STR_MAX`, `__HAVOC_ARRAY_ELEMS` or `__HAVOC_BLOCK_MAX` elements, or a declared `T[N]` | An access past a size some caller could exceed | `havocStrMax`, `havocArrayElems`, `havocBlockMax`; the macros are also retunable in the benchmark |
| A string parameter is null-terminated inside its buffer | A read past a missing terminator | none |
| A constant index states the storage a caller provides: `p[99]` gives 100 elements | A caller passing less than the function indexes | none |
| An integer parameter that indexes a pointer parameter stays inside its storage (`n < K - offset`) | A missing bounds check on `n` | `clampIntegers` |
| An integer parameter that indexes a constant-size array stays inside it: `buf[n]` with `char buf[16]` gives `n < 16` | The classic overflow of the function's own buffer by an unchecked integer | `clampFixedArrays` |
| A guard does not exempt an index: `n < 2 ? a[n] : f(n)` still clamps `n` | Bugs on the unguarded side for out-of-range `n` | only by turning the clamp off (`clampIntegers`, `clampFixedArrays`) |
| A pointer inside storage points at storage of its own, up to the depth bound; past it the function is not harnessed | A NULL or dangling inner pointer | `havocPointerDepth` (0 leaves inner pointers as nondet bytes) |
| An array of pointers ends in a NULL one past its counted elements, as `argv[argc]` does, so a walk to a NULL sentinel stops; integer clamps count only the elements before it | An off-by-one at index N that writes the slot or reads it without dereferencing (a dereference is still a NULL dereference) | `nullTerminatePointerArrays` |
| `argc` is in range and each `argv` row is a terminated string of `__HAVOC_STR_MAX` bytes | Bugs at more or longer arguments | `havocArgcMin`, `havocArgcMax`, `havocStrMax` |
| A havocked call returns valid storage, never NULL, and its writes to globals and pointer-free out-parameters are dropped (a call that would initialize a pointer through one is rejected) | Unhandled NULL returns; bugs that need the callee's side effects | none (see "Intraprocedural by Design") |
| A havocked return the caller never frees owns no heap memory (it gets static storage) | A callee that allocates a result its caller leaks | none (see "Memory Tracking") |

Two boundaries go the other way and stay covered: a function that frees its pointer
parameter, or returns memory `main` discards, is reported, because the caller's half of
that contract isn't part of the benchmark (see "Memory Tracking").

### Pointer Returns in Havocking

When havocking a call that returns a pointer, a raw nondet pointer value cannot be used
(dereferencing an arbitrary address is undefined behavior). Instead, `HavocCallsVisitor`
runs the return type through the same `planPointer`/`renderPointerStorage` pair the
harness uses for parameters (see "Pointer Shapes" above) and renders it into a generated
file-scope helper, `static T *__havoc_ret<N>(void)`, that fills its storage and returns
it. The call is replaced by a call to the helper, so the only edit to the function itself
is at its call sites, just as `helper()` becomes `__VERIFIER_nondet_int()`.

- **Fresh on every call.** The fill runs each time the helper is called, so a call in a
  loop or a `while` condition sees new values on each iteration.
- **Static storage.** The storage outlives the helper, and the variable the result is
  stored in, wherever that is declared. Sharing it between recursive activations is not a
  concern, since every in-file call is havocked. When the function frees the result the
  helper `malloc`s instead (see "Memory Tracking" below), once per call, so a free in a
  loop is never a double free.
- **Placement.** A helper goes directly before its function (above any comment attached
  to it), where every file-scope type it names is already declared. A return type declared
  inside a function has no file-scope spelling, so that call is rejected. A helper is
  emitted only if its call survives: one whose call was pruned, or whose function was
  discarded, is dropped.
- **Anywhere a call can be.** A call inside a macro or a condition is replaced like any
  other, by rewriting where its text is spelled.

A non-viable plan (a function pointer, or a pointer structure past `havocPointerDepth`)
can't be havocked, so the call is rejected and its enclosing function discarded (see
"Rejected Calls" below); a pointer return whose value is discarded is dropped.

### Memory Tracking

Pointer storage is on the stack (parameters) or static (returns), except where that would
plant a memory error the input did not have. Hiding a real one is accepted for now.

- **Freed returns get heap storage.** If the enclosing function passes a havocked return
  to library `free`/`realloc` (`HavocCallsVisitor::resultIsFreed`), static storage would
  make a correct free invalid, so the top-level storage is `malloc`'d instead (nested
  storage stays static). The check
  follows the variable or member the result is stored in, and every lvalue it is copied
  into. Always using the heap would plant leaks (a callee returning a static buffer), so
  every other return stays static.
- **Flow-insensitive, erring toward heap.** The check asks whether anything the result
  is ever copied into is freed, not whether the result reaches the free. Freeing it on
  some path means the callee returns owned memory, so a path that overwrites or drops
  it leaks in the input too and heap is faithful. The one planted error is a result
  that reaches no free (`q = p; q = other; free(q);`), whose heap storage leaks.
- **Accepted gaps.** A real callee that allocates a result the caller never frees has
  its leak hidden; that needs interprocedural analysis.
- **Future: reaching definitions.** Running the check over `clang::CFG` would give heap
  exactly when the result can reach a free, removing the planted leak above without
  anything outside the function.
- **The harness is an unknown caller.** A target that frees its pointer parameter, or
  returns memory `main` discards, is left as-is: the caller's half of the ownership
  contract isn't part of the benchmark, so a finding there is a fact about the function.

### Rejected Calls

A call whose return can't be havocked (aggregate/struct, or a non-viable pointer
plan) is rejected: `classifyCall` returns `Reject` instead of `nullopt`. So is a
call passed the address of a writable object that holds a pointer (`f(&p)`, a
`struct` with a pointer member, a decayed `char *names[4]`): dropping the call
drops the callee's write, leaving that pointer uninitialized, and a later
dereference or `free` of it is a bug the input never had. Addresses of pointer-free
objects are still havocked; their stale contents are just dropped side effects.
`VisitCallExpr` walks up to the enclosing `FunctionDecl` and taints it;
`HavocCallsConsumer` strips a tainted function to a bare declaration — same as a
no-op collapse — and excludes it from the harness.

This is not a compile-check safety net: `checkCompilable` runs `clang
-fsyntax-only`, which accepts a call to an undefined function regardless of
linkage, so leaving the call in place would not have been caught downstream. The
problem is semantic: the callee may have no definition anywhere in the output (a
header-closure prototype, or a filter-rejected sibling), and even when it does,
leaving the call real breaks the intraprocedural guarantee every other havocked
call provides.

### Cleaning Up After Havocking

Havocking hollows statements out: `helper();` becomes a bare nondet call, and a
loop whose body and increment were both calls now spins on nothing — the
transform would have *manufactured* nontermination the source didn't have. Such
residue is erased, but only under a deliberately narrow rule:

> A statement is removed if it is side-effect-free **and** contains a call this
> run havocked.

The second condition is the important one. Without it the pass becomes a
dead-code eliminator, and a benchmark would diff against upstream in places
havocking never touched. Pure-but-untouched code stays exactly as written,
including an empty loop or branch the author wrote (`while (x > 5) {}`).

A havocked call counts as side-effect-free because the transform is
intraprocedural: the callee's writes to globals and out-parameters are discarded
already, so the call contributes only its return value. A library call, or a
rejected call (see "Rejected Calls" above), is real and stays side-effecting;
it blocks removal, but a rejected call's enclosing function is discarded
separately regardless.

Because a statement can be erased after its inner calls were rewritten, verifier
declarations are decided only once traversal ends — otherwise an erased call
would leave a dangling `extern` that no compiler warning would catch.

### Include Stripping and Header Closure

The Filter step's `HeaderClosureConsumer` (`src/filter/HeaderClosure.{hpp,cpp}`) inlines
by value whatever the surviving code references out of project-local headers:
`RecordDecl`/`TypedefNameDecl`/`EnumDecl`/`VarDecl`/`FunctionDecl`, each emitted via
`Lexer::getSourceText` over its own source range, plus the macros it uses (collected by
its preprocessor half, `LocalHeaderPP`). The local `#include`s themselves are removed.
System headers are left as `#include`s, since the target machine provides them.

Transform's `IncludeFinder` still strips non-system `#include` directives, which matters
only for a standalone `transform` run on unfiltered input. Then for *standard/POSIX*
types we enforce during transformation:

- `AddStdIncludesConsumer` re-injects a standard header (`src/common/include/StdHeaders.hpp`)
  for a standard type or function it finds by walking the AST.
- `UnknownTypeDiagConsumer` patches the case where an unresolved standard type isn't even
  AST-visible. It scrapes the name straight out of the parser's `err_unknown_typename`/
  `err_undeclared_var_use` diagnostics and feeds it through the same `StdHeaders` lookup.

### Feature-Test Macros

`#define _GNU_SOURCE` and its kin only take effect above the first system header, so
nothing generated may precede them. Every stage inserts its top-of-file text (the closure
block, the `__HAVOC_*` prelude, re-injected includes) at `topInsertLoc`
(`src/common/include/FeatureMacros.hpp`): below the feature-test macros the file defines
ahead of its first include, else line 1. One defined in a project header (`config.h`) is
re-emitted by the closure at the head of its block, used or not, since no expansion site
ever names it.

### Local Header Resolution

Filter and Transform resolve each file's quoted `#include "..."` directives against a
`HeaderIndex` (`src/common/include/IncludeIndex.hpp`) built once per run over
`databaseDir`, passing matches to Clang as `-iquote` search paths (`runToolOnFile`'s
`extraIncludeDirs`, quote-only so a project header never shadows a system one) so
project-local headers actually parse instead of just being stripped later. Basename collisions across the tree are disambiguated only by rebasing
the include's own subdirectory components onto the candidate directory; a spec with no
subdirectory that still matches more than one candidate just takes the closest one.

### Preprocessing Late, Not Early

The pipeline preprocesses once, at the end (`Verifier::preprocess`). Preprocessing before
Transform would make `IncludeFinder`, `StdHeaders`, `HeaderClosure` and `pointeeFwdDecl`
unnecessary, but it is declined: `-E` is lossy and host-dependent (glibc's `_FloatNN`
typedefs already broke CBMC runs, fixable only because the `.i` has no dependents), and
the `.c` must stay readable for human audit. Header closure already supplies real
definitions, and calls inside macros are rewritten where they are written. Harness gating
and AST cost are not reasons against it; the decision is cheap to reverse.

### Preprocessor-Gated Code

The pipeline only operates on the **active** preprocessed translation unit. Functions inside
inactive `#ifdef` blocks (e.g. `#ifdef REDIS_TEST`) are invisible to all AST passes:
they are neither counted, filtered, havocked, nor harnessed. They pass through unchanged
as raw text.

### Assert Rewriting and Property Selection

Transform installs a second `PPCallbacks` hook alongside `IncludeFinder`: `AssertRewriter`
(`src/transform/include/TransformAction.hpp`, implemented in `TransformAction.cpp`) rewrites
every `assert(cond)` invocation in the main file into `((cond) ? (void)0 : reach_error())`,
an expression like `assert` itself, so it cannot capture a following `else` and still works
inside a larger expression. It
fires on `MacroExpands`, checks the expanded macro is function-like and named `assert`, and
locates the invocation's opening `(` and closing `)` in its source text — no AST node for
the call exists yet at that point in the pipeline. Only those two pieces are replaced
(`assert(` → `((`, `)` → `) ? (void)0 : reach_error())`), so the condition text stays editable by
later passes, e.g. havocking a call inside it. `reach_error` itself is defined
unconditionally in `argv_c_harness.h` as `void reach_error(void) { assert(0); }`; that
`assert` is never touched because it lives outside the main file, so there's no
self-rewriting loop.

SV-Comp's `unreach-call.prp` is checked as `LTL(G ! call(reach_error()))` — a property over
calls to a function with that literal name, not over `assert` or any C-level "reachability"
concept the verifier understands natively. Rewriting `assert` into `reach_error` is what
makes a benchmark's assertions visible to that check at all.

`CountingConsumer`'s `CountingVisitor` (reused unmodified between Filter and Verify) detects
a call to `reach_error` and sets the calling function's `Features.ReachError` flag — the
call is deliberately excluded from every other count, alongside nondet/havoc-helper calls,
so it doesn't skew the function's own metrics. `Verifier::selectProperties`
(`src/verify/Verifier.cpp`) reads the *post-transform* counts — the same map
`VerifyFunctionsConsumer` used for the threshold re-check — restricted to the one function
a benchmark harnesses (see "One Benchmark per Harnessed Function"), and picks `.prp` files
by structural signal:

- `ReachError` → `unreach-call.prp`
- `ForLoops` or `WhileLoops` → `termination.prp`
- `Operations` (a side-effecting op on a signed type) → `no-overflow.prp`
- `PointerDeref`, `MemAlloc`, or `MemFree` → `valid-memsafety.prp` (one file bundling the
  deref/free/memtrack CHECKs)

`writeBenchmarkTask` then emits the `.yml`: each selected property as a `property_file`
entry pointing at `../properties/<name>.prp` relative to `benchmarkDir`, with no
`expected_verdict`. The pipeline selects which properties are worth checking; it has no
ground truth for whether real code satisfies them (`return a + b;` on nondet ints
overflows), and BenchExec runs a task without one. When no signal selects anything, `unreach-call.prp` is attached
anyway: every generated `main` ends with `if (0) reach_error();`, so the property is trivially
true and the task still has something to check. Such a `.yml` carries a comment saying so,
and verify logs a warning naming the benchmark.

### One Benchmark per Harnessed Function

`MainGenConsumer` emits each harnessed call with its setup as a top-level `{ ... }` block
of `main`. Verify's `HarnessSplitConsumer` splits the file into a shared head, tail, and
one block per target that passed the re-check, and `Verifier::verifyFile` writes
`<stem>__<target>.c` = head + block + tail, each with its own `.yml` and `.i`. Properties
come from that target's counts alone. One compile check of the combined file covers every
split, since each is that file minus whole blocks.

### Empty Benchmark Discard

A file whose generated `main` calls no functions produces no benchmark. Transform checks
the written output with the text-based `harnessIsEmpty`
(`src/common/include/ClangToolUtils.hpp`), which looks for the exact verbatim empty main
`int main(void) {\n  if (0) reach_error();\n  return 0;\n}`. Verify discards a file when
`HarnessSplitConsumer` finds no surviving harness block, i.e. every target failed the
post-transform re-check.

### What Is Not Supported

- **Struct / union / enum parameters passed by value, and aggregate return types**: no
  `__VERIFIER_nondet_*` equivalent exists for aggregate types (see "Supported Types"
  above). A parameter of this kind gets the function body-stripped; a call *returning*
  one is rejected and its enclosing function discarded (see "Rejected Calls" above). A
  pointer *to* a struct/union is a separate case — see "Pointer Shapes" and "Pointer
  Depth".
- **Variadic functions** (e.g. `printf`-style): not harnessed; no way to
  synthesize a meaningful argument list
- **Function pointers, as a parameter or a return**: never viable (see "Pointer Shapes"),
  so a parameter of this kind is unsupported and a returning call is rejected
- **Flexible array members** (`struct Buf { int len; int data[]; }`): a pointer to such a
  record is not viable at any depth, wherever the member sits at depth >= 1 (directly or
  in an embedded record). Storage is an array of elements, `struct Buf b[N]`, and the tail is outside
  `sizeof`, so no element has room for it; the callee's `b->data[i]` would read into the
  next element, an out-of-bounds access the harness planted. Supporting it needs a
  single-element, aligned byte buffer with a fixed tail (`sizeof(struct Buf) + K *
  sizeof(int)`) plus a clamp on the in-struct length.
- **`envp` (third `main` parameter)**: `int main(int, char**, char**)` is not explicitly
  handled; only the first two parameters (`argc`, `argv`) are synthesized
- **Opaque definitions could introduce memsafety errors**: if for whatever reason some
  type is unresolved, it is still havocked as a flat `unsigned char b[__HAVOC_BLOCK_MAX]`
  block via the `Opaque` shape. However, if the real struct is larger, the callee could
  attempt out-of-bounds access, and a memory-safety verifier reports a violation that is an
  artifact of the harness. Mitigable today without code changes: `havocBlockMax` is
  emitted as a macro, so a benchmark can be retuned in place.
- **Some calls inside macros**: the Rewriter can't edit a macro *expansion*, so a call
  inside one is rewritten where its text is written — the whole macro use when the call
  is the entire expansion (`CHECK(v)`), the argument text (`MAX(helper(v), 3)`), or the
  `#define` body (which havocs every expansion). A call with no single contiguous spelling
  (`#define WRAP(f) (f(1) + 1)`) is rejected and its enclosing function discarded, so a
  benchmark never silently stays interprocedural.
- **K&R-style (old-style) definitions**: `int f(a, b) int a, b; { ... }` is handled only
  as far as stripping goes (a stripped one becomes the old-style declaration `int f();`).
  Everything else reads `FunctionDecl::parameters()` as for a prototyped function, and
  that path has little test coverage
- **Arguments of a havocked call**: the whole call is replaced, arguments included, so a
  side effect written inside one is lost: `get(a, i++)` becomes a nondet value and `i` is
  no longer incremented, which can turn a terminating loop into a non-terminating one

## Internal Structure: the Clang AST Pipeline Pattern

Filter, Transform, and Verify share the same Clang tooling skeleton. Each tool wires a
sequence of AST consumers into a `MultiplexConsumer`; all consumers share one `Rewriter`
and communicate through shared state passed into each consumer's constructor (Filter's
`toFilter` map and `toRemove` vector; Verify's `counts` map and its own `toRemove`).
The Rewriter's edited buffer is flushed to the output file in `EndSourceFileAction`.
Verify deliberately *reuses* Filter's `CountingConsumer` and `RemoveConsumer` rather than
reimplementing them, so the counting and stripping semantics cannot drift between the two
stages.

```mermaid
flowchart TB
    DRV["Filterer / Transformer / Verifier<br/>(tool driver)"]
    FAC["FrontendActionFactory<br/>(carries config args)"]
    ACT["FilterAction / TransformAction / VerifyAction<br/>(ASTFrontendAction)"]
    MUX["MultiplexConsumer"]

    DRV --> FAC --> ACT --> MUX

    subgraph filterC["Filter consumers (in order)"]
        F1["CountingConsumer<br/>count AST nodes per function → <code>toFilter</code>"]
        F2["FilterFunctionsConsumer<br/>apply thresholds/param gate → <code>toRemove</code>"]
        F3["RemoveConsumer<br/>strip rejected bodies to prototypes"]
        F4["HeaderClosureConsumer<br/>inline local-header decls + macros"]
        F1 --> F2 --> F3 --> F4
    end

    subgraph transformC["Transform consumers (in order)"]
        T1["HavocCallsConsumer<br/>havoc in-file calls"]
        T2["MainGenConsumer<br/>rename main, synthesize int main(void),<br/>insert __HAVOC_* bounds + argv_c_harness.h include"]
        T3["AddStdIncludesConsumer<br/>re-inject needed standard headers"]
        T1 --> T2 --> T3
    end

    subgraph verifyC["Verify consumers (in order)"]
        V1["CountingConsumer<br/>(reused from Filter) fresh counts"]
        V2["VerifyFunctionsConsumer<br/>re-apply thresholds, exempt generated"]
        V3["RemoveConsumer<br/>(reused from Filter) strip rejected bodies"]
        V4["HarnessSplitConsumer<br/>split main into one block per surviving target"]
        V1 --> V2 --> V3 --> V4
    end

    MUX --> filterC
    MUX --> transformC
    MUX --> verifyC

    RW[("shared Rewriter<br/>+ per-stage toFilter/toRemove/counts state")]
    filterC -.-> RW
    transformC -.-> RW
    verifyC -.-> RW
    RW --> OUT[/"output .c file<br/>(flushed in EndSourceFileAction)"/]
```

Verifier nondet naming, suffix→C-type mappings, and the `isVerifierGenerated`
generated-artifact check live in `src/common/include/VerifierNames.hpp`, shared by all
stages.

### Clang Version Portability

The pipeline supports Clang 20 through the current release. `CMakeLists.txt` enforces
only the floor, `scripts/install.sh` installs 20, and development happens on newer
releases, so the same source has to produce the same benchmarks on every version in
that range.

The AST is where versions drift, specifically in *sugar*: the wrapper `Type` nodes that
record how a type was spelled (`TypedefType`, `ParenType`, `AttributedType`, ...) without
changing what it is. Clang 21 removed `ElaboratedType`, so `struct S` is a bare
`RecordType` on 21+ but `ElaboratedType → RecordType` on 20. Code that tests the outermost
node with `dyn_cast<RecordType>` therefore succeeds on one version and silently fails on
the other — not a compile error, just a struct quietly misclassified.

The rule is to inspect types only through accessors that desugar: `getAs<T>()`,
`getAsTagDecl()`, `getAsArrayTypeUnsafe()`, `getPointeeType()`, `getCanonicalType()`.
These step past whatever sugar a given version inserts and are stable across the range.
Casting the *result* of one of them is fine; casting a raw `Type*` or a `TypeLoc` (whose
`getAs<T>()`, unlike `Type`'s, does not desugar) is not. Version-specific classes such as
`ElaboratedType` are not named at all; one that is genuinely unavoidable is fenced with
`#if CLANG_VERSION_MAJOR`.
