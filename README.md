<!--
SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project

SPDX-License-Identifier: Apache-2.0
-->

# ArgV C Transformer

[![Build and Test](https://github.com/unl-pal/argv-c-transformer/actions/workflows/ci.yaml/badge.svg)](https://github.com/unl-pal/argv-c-transformer/actions/workflows/ci.yaml)
[![License: Apache 2.0](https://img.shields.io/badge/license-Apache%202.0-blue)](LICENSE)
[![Release](https://img.shields.io/github/v/release/unl-pal/argv-c-transformer)](https://github.com/unl-pal/argv-c-transformer/releases)

ArgV C Transformer takes C source files or directories and converts them into
[SV-Comp](https://sv-comp.sosy-lab.org/) style verification benchmarks. It uses
Clang/LLVM's C++ APIs to parse and rewrite C ASTs according to user-defined
parameters that determine what makes a file and its functions interesting
candidates for verification. In addition, we provide a python [downloader](scripts/downloader.py)
script to aid in downloading and filtering open-source Github repositories.
Otherwise the tool can be pointed to any local repositories as the user desires.

## Contents

- [Setup](#setup)
  - [Quick build and install (script)](#quick-build-and-install-script)
  - [Prerequisites](#prerequisites)
  - [Build](#build)
- [Running](#running)
  - [Configuration](#configuration)
- [Reproducibility](#reproducibility)
  - [Pinned system headers (sysroot)](#pinned-system-headers-sysroot)
  - [Pinned Clang](#pinned-clang)
- [Testing](#testing)
- [Downloader (optional)](#downloader-optional)
- [Repository Layout](#repository-layout)

## Setup

`argv-c` is the one binary most users need. It runs the whole filter ->
transform -> verify pipeline (see [Running](#running)). The install script
below is the quickest way to get it; manual build instructions follow for
more control.

### Quick build and install (script)

There's no prebuilt binary because `argv-c` dynamically links `libclang-cpp`/`libLLVM`
at runtime. Instead, clone the repo and run the install script, which sets up
the toolchain if needed, then builds and installs `argv-c`. It uses `sudo` for
package installs and for the default install prefix.

```sh
git clone https://github.com/unl-pal/argv-c-transformer
cd argv-c-transformer
./scripts/install.sh              # installs to the default CMake prefix
./scripts/install.sh --prefix ~/.local   # or install elsewhere
```

By default the script pins the environment to SV-COMP's (see
[Reproducibility](#reproducibility)): it builds against Clang 20, installing it
via apt or Homebrew if needed, and fetches the pinned system headers, which
`argv-c` and the `build/` binaries then use automatically. It leaves a full
build in `build/`, so the [tests](#testing) and the
[tutorial](docs/tutorial/Tutorial.md) work straight after it. Where Clang 20 isn't available (e.g. Arch),
it builds with the newest Clang 20+ on `PATH` and warns. `--any-clang` accepts
any Clang 20+ without looking for 20, and `--no-sysroot` skips the headers.

### Prerequisites

The project requires clang/LLVM 20 or newer (`CMakeLists.txt` enforces this at
configure time), and Clang 20 itself is recommended (see
[Pinned Clang](#pinned-clang)) - below are some examples for different platforms.

**macOS**

```sh
brew install cmake ninja llvm lld
```

**Linux (Debian/Ubuntu)**

```sh
sudo apt install cmake ninja-build \
  clang-20 libclang-20-dev libclang-cpp20-dev llvm-20-dev lld-20 \
  zlib1g-dev libzstd-dev libedit-dev
```

**Arch Linux (pacman)**

```sh
sudo pacman -S cmake ninja clang lld
```

**Fedora (dnf)**

```sh
sudo dnf install cmake ninja-build clang clang-devel llvm-devel lld \
  zlib-devel libzstd-devel libedit-devel
```

Other package managers should have LLVM/Clang 20+ available too.

### Build

This project uses CMake and Ninja. To build it (as a Release build unless
`CMAKE_BUILD_TYPE` says otherwise) run:

```sh
cmake -B build -S . -G Ninja
ninja -C build
```

On Debian/Ubuntu, where the packages install `clang-20` rather than `clang`,
point CMake at it as shown under [Pinned Clang](#pinned-clang).

Each stage's binary and the full `argv-c` version can then be found and run from
the `build/` directory. Additionally, it is recommended to put argv-c on your path:

```sh
cmake --install build
```

This installs `argv-c` to the standard CMake prefix (`/usr/local` by default).
Pass `--prefix <dir>` to install elsewhere, e.g. `cmake --install build --prefix ~/.local`.

## Running

`argv-c` takes up to two positional arguments: an input path (directory
of C files, or a single `.c` file) and/or a config file, in either order.
At least one is required. Starting off users will likely want to run
the pipeline on some repo(s) without filtering to see what kind of
benchmarks are generated.

`argv-c` runs the pipeline and outputs final benchmarks in `<input>-benchmarks`.
Intermediate `-filtered`/ `-transformed` directories are removed afterwards
unless the config file names `filterDir` or `transformDir` under
\[Stage Directories\]. A stage refuses to write into an output directory that
already has files in it: delete it first, or set `cleanOutput=true`.

Each input file yields one benchmark per function the harness calls:
`foo.c` with harnessed functions `bar` and `baz` becomes `foo__bar.c` and
`foo__baz.c`, each with its own `.yml` task file and preprocessed `.i`. The
`.yml` lists the properties to check without an expected verdict: the pipeline
picks properties from what the function does, and cannot know whether they hold.

```sh
argv-c <config>              # dirs and thresholds from the config file
argv-c <repo-dir>            # no config needed: built-in defaults,
                             #   output goes to <repo>-benchmarks/ in the
                             #   working directory
argv-c <repo-dir> <config>   # thresholds from config, input from CLI
```

Users can run single stages if building from source.

```sh
./build/filter    <repo-dir>          # filter stage only    → <repo>-filtered/
./build/transform <repo>-filtered     # transform stage only → <repo>-transformed/
./build/verify    <repo>-transformed  # verify stage only    → <repo>-benchmarks/
```

### Configuration

Configuration allows the user to set thresholds for filtering and other choices
that affect the generated benchmarks. Config files use INI syntax. Any
positional argument that isn't a directory or a `.c` file is treated as the
config file, regardless of its name or extension. See `settings.config` for
every option; note that it sets three values (`FileLoC`, `debugLevel`,
`Concurrency`) differently from the built-in defaults a config-free run uses.

- `[Complexity Requirements]` - per-function `min,max` thresholds: `ForLoops`, `WhileLoops`, `IfStmt`, `CallFunc`, `Param`, `Operations` (a bare value is a minimum with no upper bound; unset metrics default to `0,9999`)
- `[Feature Requirements]` - per-function gates: `require` | `forbid` | `ignore` (default): `Concurrency`, `FloatingPoint`, `PointerOrArray`, `PointerDeref`, `MemAlloc`, `MemFree`
- `[File Settings]` - `FileLoC` (whole-file line count, a `min,max` range like the complexity thresholds), `fileTimeoutSecs`, `fileMemoryMB` (per-file memory cap in MB, Linux only; 0 = auto, three quarters of RAM split across workers, at least 1024), `nproc` (files processed concurrently per stage; 0 = auto, three quarters of detected cores; higher values are capped at the core count), `keepCompilesOnly` (default true: discard files that fail the compile check), `cleanOutput` (default false: true wipes a non-empty output directory instead of stopping), `debugLevel` (0–4, default 0), `sysroot` (see [Reproducibility](#reproducibility))
- `[Havoc Settings]` - bounds emitted as `__HAVOC_*` macros into each benchmark: `havocArgcMin`, `havocArgcMax`, `havocStrMax`, `havocBlockMax`, `havocArrayElems`, plus:
  - `clampIntegers` (default true): bound each integer param that indexes a pointer param so the index stays inside that pointer's storage, sized from the body's constant indices where it has them
  - `clampFixedArrays` (default true): also bound integer params that index a constant-size array, such as a local `buf[16]`, to its length
  - `havocPointerDepth` (default 2): how many levels of pointers inside havocked storage get storage of their own; a function needing more is not harnessed; 0 = generic model, inner pointers left nondet
  - `havocFieldwise` (default true): typed per-field nondets; false = bulk `__VERIFIER_nondet_memory`; ignored at `havocPointerDepth=0`, which always bulk-fills
  - `nullTerminatePointerArrays` (default true): storage whose elements are pointers (a `char **`) gets one NULL past its counted elements, as `argv[argc]` is, so code walking to a NULL sentinel stops; integer clamps still count only the real elements; ignored at `havocPointerDepth=0`
- `[Stage Directories]` - `databaseDir`, `filterDir`, `transformDir`, `benchmarkDir`

## Reproducibility

`argv-c` assumes SV-COMP's environment (x86_64 Ubuntu 24.04, glibc 2.39):
Clang 20 and a pinned sysroot, which `scripts/install.sh` sets up by default.
Without them, two machines can turn the same input into different benchmarks:
different `.i` text, different compile-check discards, even a different
`language_version`.

### Pinned system headers (sysroot)

The `.i` files inline whichever system headers clang finds (e.g. glibc 2.17's
`<stdio.h>` adds `extern struct _IO_FILE_plus` declarations that newer glibc
does not). The pinned sysroot fixes them. `scripts/install.sh` fetches it by
default, into the repo for the `build/` binaries and beside the installed
`argv-c`. After a manual build, fetch it directly:

```sh
scripts/make-sysroot.sh                  # → <repo>/sysroot/ubuntu-24.04-amd64 (or pass a directory)
```

This downloads four Ubuntu 24.04 `-dev` packages (glibc 2.39, Linux 6.8
headers), checks each against a pinned sha256, and keeps only their headers
(~13 MB). It needs `curl`, `ar` (binutils), `sha256sum` or `shasum`, and
`zstd`; `install.sh` installs the missing ones on apt systems. The result does
not depend on the machine that built it, so it can be copied to others.

A binary finds the sysroot on its own, relative to itself:
`<prefix>/share/argv-c/sysroot/` when installed, `<repo>/sysroot/` from `build/`. To use a
sysroot elsewhere, set `sysroot=<dir>` under `[File Settings]`. Every clang
invocation then gets
`--sysroot` and `--target=x86_64-linux-gnu`:

- The host's `/usr/include` is no longer searched, so sources that include
  headers the sysroot lacks (e.g. `<zlib.h>`) fail the compile check and are
  discarded.
- Benchmarks are parsed for x86_64 Linux, the platform SV-COMP runs on, which
  fixes `char` signedness, `long double` and `va_list` regardless of the host.

Set `sysroot=host` to generate with the host's own
headers instead: macOS uses the Xcode SDK, Linux uses `/usr/include`. On a
non-x86_64 host that also means the host's target, so `char` signedness and
`long double` differ from SV-COMP's and `argv-c` warns. It also warns when no
sysroot is found at all. Run with `debugLevel=1` to see which header root each
stage used.

### Pinned Clang

What `argv-c` accepts and how it parses is decided by the libclang it was
**built** against, not by the `clang` on `PATH`. It also takes its builtin
headers (`stddef.h` and friends) from that same LLVM installation, so no
particular `clang` needs to be on `PATH` at runtime. Clang versions differ in ways that change output (Clang 21
reports GNU case ranges as a C2y extension, for example), so build against
Clang 20 to pin it. `./scripts/install.sh` does this by default on apt and
Homebrew systems, installing Clang 20 unless one is already present. The
manual equivalent, with the packages from [Prerequisites](#prerequisites):

**Linux (Debian/Ubuntu)**

```sh
cmake -B build -S . -G Ninja \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 \
  -DLLVM_DIR="$(llvm-config-20 --cmakedir)"
ninja -C build
```

**macOS (Homebrew)**

```sh
brew install cmake ninja llvm@20 lld
LLVM20="$(brew --prefix llvm@20)"
cmake -B build -S . -G Ninja \
  -DCMAKE_C_COMPILER="$LLVM20/bin/clang" -DCMAKE_CXX_COMPILER="$LLVM20/bin/clang++" \
  -DLLVM_DIR="$LLVM20/lib/cmake/llvm" -DCMAKE_OSX_SYSROOT="$(xcrun --show-sdk-path)"
ninja -C build
```

With `--any-clang`, `scripts/install.sh` reuses any Clang 20+ already on
`PATH`, and through Homebrew installs the latest `llvm`.

## Testing

After building you can run the test suite (GoogleTest is fetched automatically by CMake):

```sh
ctest --test-dir build
```

Four suites run, and a fifth check sits outside `ctest`:

- **`filter_tests`** - unit tests for the filter stage's AST counting
  (`tests/filter/`), plus the shared-code unit tests in `tests/common/`
  (`ConfigParser`, `HavocPolicy`, `IncludeIndex`, `WorkerPool`,
  `ClangToolUtils`).
- **`transform_tests`** - golden-file tests for the transform stage
  (`tests/transform/`). Each case is a pair of files in
  `tests/transform/cases/`: `<name>.input.c` is fed through the full transform
  pipeline (include stripping → call havocking → main generation →
  `argv_c_harness.h` prelude) and the output must match `<name>.expected.c`
  exactly.
- **`transform_stage_tests`** - end-to-end tests driving the transform stage
  entry point directly (`tests/transform/`).
- **`verify_stage_tests`** - end-to-end tests for the verify stage (threshold
  re-check, per-function benchmark splitting, task files), plus the filter's
  header closure behavior (`tests/verify/`).
- **Smoke test** - runs the built stage binaries end to end on
  `tests/smoke/samples`:

  ```sh
  ./tests/smoke/run_smoke_test.sh ./build/filter ./build/transform ./build/verify
  ```

To add a transform test, drop a new `<name>.input.c` into the cases directory
(support headers can sit alongside; quoted includes resolve there) and generate
its golden:

```sh
UPDATE_GOLDENS=1 ./build/tests/transform_tests
```

Review the generated/changed `.expected.c` files like any other code change -
this is also how goldens are refreshed after an intentional behavior change.

Note: test cases that include system headers are skipped (with an explanatory
message) when the clang resource directory cannot be resolved, which happens
only if the LLVM the binaries were built against has since been removed.

## Downloader (optional)

The downloader fetches C source repositories from GitHub for use as pipeline
input. It needs only Python 3's standard library.

`downloader.py` has its own config, separate from `settings.config` (which
the filter/transform/verify/argv-c pipeline reads) since `argv-c` never
invokes the downloader. It's a standalone step you run first to populate a
`databaseDir` for the pipeline to later read as input. See
`scripts/downloader.config` for the default, or write your own with a
`[File Locations]` `databaseDir` pointing to where repositories should be
cloned, then run:

```sh
./scripts/downloader.py scripts/downloader.config
```

This uses a CSV index of repositories (`csv` setting, default `repos.csv`),
and applies the `[Downloader]` section's criteria (CSV column filters like
`language`, `stars`, `size`), and stops after `projectCount` repos. For each
repo it downloads the tarball and extracts only the `*.c`/`*.h` files. To fetch
one known repo instead, set `repo=owner/name` under `[Downloader]`; no CSV or
filter is consulted.

Alternatively, pass a `.csv` file directly instead of a `.config`:

```sh
./scripts/downloader.py <repos.csv>
```

This treats the file as a plain list of repos (its `repository` column) and
downloads every row unconditionally, with no filtering, into the default
`repos/` directory.

## Repository Layout

- `src/` - the C++ pipeline (filter/transform/verify/full stages, plus shared
  headers under `src/common/`).
- `scripts/` - standalone tooling that isn't part of the C++ build:
  `install.sh` ([Quick build and install](#quick-build-and-install-script)),
  `make-sysroot.sh` ([Pinned system headers](#pinned-system-headers-sysroot)) and
  `downloader.py`/`downloader.config` ([Downloader](#downloader-optional)).
- `properties/` - SV-Comp property files (`.prp`, with a `.md` description
  each) that generated benchmarks' `.yml` task files point to, e.g.
  `unreach-call.prp`, `termination.prp`.
- `tests/` - the CMake-driven test suite (`ctest --test-dir build`) and the
  smoke test; see [Testing](#testing).
- `docs/` - `Design.md` (design rationale and known limitations) and a
  worked-example tutorial (`docs/tutorial/`).
- `settings.config` - the default pipeline config (filter/transform/verify
  thresholds); see [Configuration](#configuration).
- `repos.csv` - the default CSV index of repositories the downloader reads;
  see [Downloader](#downloader-optional).
