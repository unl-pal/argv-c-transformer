# Tutorial: Downloading, Filtering, Transforming, and Verifying a Toy Repo

This walks through all four pipeline stages - Download, Filter, Transform,
Verify - end to end on a tiny, purpose-built C project, so you can see
exactly what each stage does to real source before diving into `../Design.md`.

The toy project lives in its own repo,
[`natsteven/argc-example`](https://github.com/natsteven/argc-example). It's
small on purpose: one function with no loops, one function with a struct
parameter, one function that has a loop and calls another in-file function,
and a `main` that ties them together. Each of those choices exercises a
different part of the pipeline.

All commands below are run from the `argv-c-transformer` repo root. Two
config files are checked in for this tutorial:

- `docs/tutorial/download.config` - `downloader.py`'s own config, used only
  for step 1 below. It names the repo to download and where to put it.
- `docs/tutorial/tutorial.config` - read by `filter`/`transform`/`verify`
  (steps 2-4). It names each stage's directory and sets one threshold.

They're separate because `downloader.py` is a standalone script the C++
pipeline never invokes (see `../../README.md`'s Downloader section). Have a
quick look at both to see some of the available settings. Every path they use
is under `docs/tutorial/` (`source-files`, `filtered-files`,
`transformed-files`, `benchmark-files`).

## 0. Prerequisites

Build the project first, by either route in the `README`: the install script
or a manual build both leave the stage binaries in `build/`. The tutorial runs
each stage separately from there to show what it does; `argv-c` runs all three
in one go. Python 3 is needed for step 1 only.

Each stage stops if its output directory already holds files, so to repeat a
step, delete that step's directory under `docs/tutorial/` first.

## 1. Download

To download this tutorial toy example run the downloader script with the
config path as shown:

```sh
./scripts/downloader.py docs/tutorial/download.config
```

Normally, `downloader.py` reads a CSV index of repositories and downloads the
`.c`/`.h` files of every one that meets the config's column filters, such as
`language` or `stars` (see `README.md`'s Downloader section and
`scripts/downloader.config`). It alternatively accepts a `repo` setting under
`[Downloader]` that downloads just that repo, no criteria applied, as here.

The result is the file:

```
docs/tutorial/source-files/natsteven/argc-example/src/example.c
```

Have a look at the source code to get an idea of what it looks like before the
filter and transform stages.

## 2. Filter

```sh
./build/filter docs/tutorial/tutorial.config
```

Have a look at the output:
`docs/tutorial/filtered-files/natsteven/argc-example/src/example.c`:

Three things happened:

- **`add`** - 0 for-loops, fails the `ForLoops = 1,9999` threshold. Its body
  (`{ return a + b; }`) was replaced with `;`, leaving a bare prototype.
- **`print_point`** - has no `for` loop either, but more importantly takes a
  `Point` (struct) parameter. Structs have no `__VERIFIER_nondet_*`
  equivalent, so the parameter-type gate strips it regardless of loop count.
- **`sum_range`** and **`main`** both have a `for` loop, so both keep their
  bodies untouched at this stage; filtering only body-strips, it never
  rewrites the surviving code. Note that `main` is checked against the same
  `ForLoops` threshold as any other function here; it's exempt only from the
  parameter-type gate, not from complexity thresholds (see `../Design.md`'s
  *Main Handling* section).

A function "survives" when the generated harness will be able to call it; the
rest are kept only as declarations.

`add` and `print_point` keep their prototypes (`int add(int a, int b);`, not
a deleted declaration). This matters for the next stage: Transform's
`HavocCallsVisitor` needs the prototype to know `add`'s return type when it
replaces the call inside `sum_range`.

## 3. Transform

```sh
./build/transform docs/tutorial/tutorial.config
```

Now we have `docs/tutorial/transformed-files/natsteven_argc-example_src_example.c`:

Walking through what changed:

- **Havoc calls** - `add(total, i)` inside `sum_range` became
  `__VERIFIER_nondet_int()`, a value the verifier treats as any `int`. `add`
  is declared in this file (even though its body is gone), so its call sites
  are havocked rather than kept as-is; the `int` return type came from the
  surviving prototype. In the old `main`, `sum_range(10)` became
  `__VERIFIER_nondet_int()` the same way, and `print_point(p);` was erased
  outright, since a `void` call has no value to replace.
- **Prototypes dropped** - with no call left that names them, the bare `add`
  and `print_point` prototypes were removed. Their comments stay.
- **Main generation** - the original `main` was renamed to `original_main`.
  A fresh `int main(void)` was appended that calls every function that still
  has a body, each in its own `{ ... }` block: `sum_range` (with a havocked
  `int` argument) and `original_main` (with no arguments, since it took none).
  It ends with `if (0) reach_error();`, which gives every benchmark a
  reference to `reach_error`, the function SV-COMP's reachability property
  is defined over.
- **Prelude** - five `#define __HAVOC_*` bounds and
  `#include "argv_c_harness.h"` were inserted at the top. The header declares
  the `__VERIFIER_nondet_*` functions and defines the helpers a harness may
  use; the bounds size the storage built for pointer parameters (none here)
  and can be edited in the benchmark afterwards.
- **Filename flattening** - the nested path
  `natsteven/argc-example/src/example.c` became
  `natsteven_argc-example_src_example.c`: `Transformer::flattenedOutputPath`
  strips the `filterDir` prefix and joins whatever's left with underscores.

Transform is purely source→source - just this one `.c` file is written.
Everything else a benchmark needs (a re-check that havocking didn't shrink a
function below threshold, the compile check, the split into one benchmark per
function, the `.yml` task file, and preprocessing to `.i`) is the next stage's
job.

## 4. Verify

```sh
./build/verify docs/tutorial/tutorial.config
```

Output, in `docs/tutorial/benchmark-files/`:

```
argv_c_harness.h
natsteven_argc-example_src_example__original_main.c
natsteven_argc-example_src_example__original_main.i
natsteven_argc-example_src_example__original_main.yml
natsteven_argc-example_src_example__sum_range.c
natsteven_argc-example_src_example__sum_range.i
natsteven_argc-example_src_example__sum_range.yml
```

Verify reparses Transform's output from scratch (Transform's edits are
Rewriter text edits, not AST edits, so only a fresh parse sees the
post-transform shape) and re-applies the `ForLoops` threshold per function.
Both `sum_range` and `original_main` still have their loop, so nothing is
repaired; a function that havocking dropped below a threshold would lose its
body and its call in `main`. The generated `main` itself is exempt.

The file is then checked to compile, and split into **one benchmark per
function `main` calls**: each `.c` is the transformed file with only that
function's block left in `main`, so a verifier's answer is about that one
function. `argv_c_harness.h` is written once for all of them.

Each `.yml` task file is what the SV-COMP benchmark runner consumes.
`input_files` points at the preprocessed `.i` (produced by
`Verifier::preprocess`), not the `.c` directly, and `language_version` is the
lowest C standard the file compiled under. The properties are chosen from what
the function does - here `termination` for the loop and `no-overflow` for the
signed arithmetic - and are listed without an expected verdict, because the
pipeline does not know whether they hold.

## Where to go next

- `../Design.md` - the design choices, limitations, and downstream-verifier
  quirks behind the pipeline (unsupported types, intraprocedural-by-design,
  pointer-return havocking, etc.)
- `settings.config` at the repo root - every filter/transform/verify setting,
  documented inline.
- `argv-c <dir>` or `argv-c <config>` - the same filter → transform → verify
  sequence in one binary, for a real (non-toy) input.
