# System Headers and Language Version

Status: **opt-in.** A pinned sysroot is used when `sysroot=` (or
`$ARGV_SYSROOT`) is set; otherwise every stage parses against the host's
headers. The language-version ladder always runs. This note records how both
work and what was measured.

Policy: support as many environments as possible, default toward what SV-COMP
expects, and keep everything that downloads or pins (sysroot, a specific Clang)
optional. Reproducing output across machines is a nice-to-have, not a goal the
tool imposes. Where the output will meaningfully differ from SV-COMP's
platform, the tool warns instead of refusing.

## The problem: the `.i` is a function of the host

The `.c` keeps `#include <stdio.h>` by reference (see "Header closure" in
`CLAUDE.md`), but the `.i` a verifier reads has every system header inlined, and
which ones it gets is decided by whatever machine ran the pipeline. Four things
leak into the output from the host:

| what | how it varies | effect on benchmarks |
|---|---|---|
| glibc version | 2.39 (Ubuntu 24.04) vs 2.44 (this dev box) | different `.i` text, e.g. 2.44 adds `__attribute__((__cold__))` to `abort`; newer glibc emits typedefs (`_FloatNN`, `__cfloat128`) some verifiers reject |
| third-party `-dev` packages | whatever happens to be installed | a file including `<zlib.h>` compiles on one host and is discarded on another |
| target | the host's default triple | `char`/`wchar_t` signedness, `long double` format, `va_list` layout (table below) |
| `-std` | glibc gates declarations on `__STDC_VERSION__` and `__STRICT_ANSI__` | which files compile, and what `language_version` they get |

Targets differ in ways that change what a benchmark *means*, not only which
header paths are searched:

| target | `char` | `wchar_t` | `long double` |
|---|---|---|---|
| `x86_64-linux-gnu` (SV-COMP) | signed | signed | 16 B, x87 80-bit |
| `aarch64-linux-gnu` | unsigned | unsigned | 16 B, IEEE quad |
| `arm64-apple-darwin` | signed | signed | 8 B (same as `double`) |

## Pinned sysroot

`scripts/make-sysroot.sh` fetches four Ubuntu 24.04 release-pocket packages
(`libc6-dev` 2.39, `linux-libc-dev` 6.8, `libcrypt-dev`, `rpcsvc-proto`), checks
each against a pinned sha256, and extracts only `usr/include`. Ubuntu 24.04 is
what the SV-COMP machines run, so benchmarks are parsed with the headers the
verifiers' own environment has.

When configured, `sysrootArgs()` (`src/common/include/ClangToolUtils.hpp`)
passes two flags to every clang invocation in every stage:

- `--sysroot=<dir>`: `-isysroot` does not relocate `/usr/include` on Linux,
  so the host's headers would still be searched.
- `--target=x86_64-linux-gnu`: the sysroot's arch-specific headers live in
  `usr/include/x86_64-linux-gnu/`, and any other target fails at once
  (`'bits/libc-header-start.h' file not found`). More importantly, it fixes the
  semantics above to SV-COMP's platform.

The target is a property of the output, not of the host, so it is the same on
every machine. In principle no cross toolchain is needed: the pipeline only
parses and preprocesses, never links, and clang's target descriptions
(`clang/lib/Basic/Targets`) are compiled in whatever LLVM backends were built.
This has been checked only on x86_64 Linux so far.

Without a sysroot, clang parses for the host's own target. On a non-x86_64 host
that changes the semantics in the table above, so `configureSysroot` prints a
warning once per run (`hostTargetWarning`). The run proceeds: a benchmark built
for ARM is still a benchmark, just not one shaped like SV-COMP's. With a sysroot
configured the target is pinned to x86_64, so no warning is printed. Leaving
`sysroot` unset is always a way around the pin.

`Verifier::preprocess` also passes `-fmacro-prefix-map=<outDir>/=`, so the
harness's `assert()` expansion of `__FILE__` does not bake this machine's
output path into the `.i`.

## Language version

The `.yml`'s `language_version` must describe the `.i`, and the `.i`'s
contents depend on `-std` (glibc reads `__STDC_VERSION__` and
`__STRICT_ANSI__`). `Verifier::checkCompilable` therefore picks the standard,
and that one value goes to both `preprocess` (`-std=`) and `writeBenchmarkTask`
(`language_version:`), so the check, the `.i` and the label always agree.
sv-benchmarks accepts the GCC/Clang `-std` spellings (`LANGUAGE_VERSIONS` in
`c/check.py`).

```
gnu11 ──fail──► gnu23 if the errors mention a "C23 extension", else discard
  │
  pass ──► c99 → gnu99 → c11 → (fallback) gnu11
```

Each rung runs with `-Werror=c11-extensions -Werror=c23-extensions`, since
clang otherwise accepts newer features silently as extensions in older modes.
The strict `c` rungs add `-Werror=gnu -Werror=c2y-extensions` (Clang 21+ files
case ranges under C2y, not GNU). `-pedantic-errors` is deliberately not used:
it also fails on constraint violations clang tolerates in every mode (macro
redefinition, pointer-sign mismatches), which carry no information about the
version, and it halved strict-`c99` yield on redis.

Why `gnu11` first: every survivor needs at most `gnu11` (C17 parses the same as
C11, and `c99 ⊂ gnu99 ⊂ gnu11`, `c11 ⊂ gnu11` in practice), so a file that fails
`gnu11` is discarded after one parse. That is the same cost as a single compile
check, and discards are the majority today (234 of 372 redis files). Survivors
pay one to three extra parses. Bottom-up (`c99` first) would be cheaper only if
fewer than about a quarter of files were discarded. `gnu23` is outside the chain
because C23 is not a superset: it removes K&R definitions and makes `bool` a
keyword.

Accepted imprecisions:

- A file that defines its own function under a name glibc declares only at C11
  (a home-grown `aligned_alloc` with a different signature) clashes at `gnu11`
  and is discarded, though it would pass `c99`. The previous single `gnu17`
  check discarded it too.
- `language_version` is chosen once per input file, on the combined file before
  the per-target split. A split may need less than the combined file did; the
  label is still correct, only not minimal.
- A `gnu23` file is only found when the `gnu11` failure text says "C23
  extension". A miss discards the file, which is what the old check did with all
  C23 code.

## Measurements

Redis from MR-repos (441 `.c`, 372 transformed, 103 producing benchmarks), on
glibc 2.44 / Clang 23.

| | host headers | pinned sysroot |
|---|---|---|
| benchmarks produced | 103 | 103 |
| `c99` / `gnu99` / `c11` / `gnu11` (788 splits) | 593 / 127 / 36 / 32 | 593 / 127 / 36 / 32 |
| `.i` text | this host's glibc 2.44 (adds `__cold__`, …) | glibc 2.39 on any host |

The ladder added no measurable time to the verify stage compared with the
single compile check (both in the 4–6 s range across runs).

Sysroot size: 13 MB raw, 1,490 files, 1.7 MB as `tar | zstd -19`. The `argv-c`
binary is 13 MB.

Across all of MR-repos (6,054 `.c`), 11,066 `#include <…>` sites; 2,712 (25%)
name a header the pinned sysroot lacks, but only 369 (3.3%) of those exist on
this host (curl, zlib, X11, openssl, libpng, bzip2…). Most of the rest are the
projects' own headers spelled with angle brackets (`<config.h>`: 141 sites, 33
copies inside the repos; VisIt; `ft2build.h`) or Windows headers no Linux host
has.

## Trade-offs

For pinning:

- Byte-reproducible `.i`, compile-check outcome and `language_version` across
  hosts, so a dataset can be regenerated and golden tests do not depend on the
  developer's distribution.
- The environment matches SV-COMP's, so header-level verifier issues (CBMC and
  `_FloatNN`, CPAchecker and `__mode__(__TC__)`) are found and fixed once.
- macOS output becomes Linux-shaped. Without a sysroot a Mac run inlines Darwin
  SDK headers into a `.i` labeled `data_model: LP64`.
- Losing host-only libraries is arguably correct. Only calls to functions
  defined in the file are havocked, so a benchmark that compiles because the
  host has `zlib.h` still calls zlib functions no verifier has a model for.

Against:

- Host-library yield, about 3% of include sites on this machine and close to
  0% on a bare CI box. That yield is host-dependent, which is what pinning removes.
- Redistribution. glibc headers are LGPL-2.1+, kernel UAPI headers GPL-2.0 with
  the syscall note. Embedding them obliges shipping notices and an LGPL source
  offer; downloading at install time redistributes nothing.
- Not everything is pinned. Clang's own headers (`stddef.h`, `stdatomic.h`,
  `stdbool.h`) and predefined macros still vary across the supported Clang 20+
  range.
- The pin needs bumping when SV-COMP moves Ubuntu release. Release-pocket
  packages stay put for the release's life and move to old-releases.ubuntu.com
  afterwards; `UBUNTU_MIRROR` covers that.

## Next steps

1. **Optional pinned install.** A flag such as `scripts/install.sh --pinned`
   that (a) runs `make-sysroot.sh` into the install prefix
   (`share/argv-c/sysroot`), which `argv-c` then picks up when no `sysroot` is
   configured, and (b) installs a fixed Clang major (`clang-20` on apt,
   `llvm@20` on brew) instead of reusing whatever Clang 20+ is present. The
   plain install keeps downloading nothing beyond the toolchain. Parsing
   behavior is set by the libclang argv-c is *built* against
   (`CLANG_VERSION_MAJOR`), not by the `clang` on `PATH`, which only supplies
   the resource dir (`getResourceDir` already refuses a major mismatch). So
   pinning Clang means pinning the build. Today `install.sh` already pins 20 on
   apt, but brew's `llvm` tracks the latest release. Version drift is real: case
   ranges moved from `-Wgnu` to `-Wc2y-extensions` in Clang 21, and the ladder's
   "C23 extension" match depends on diagnostic text.
2. **Provenance, at no cost.** Record what the run used in the benchmark header
   comment next to the argv-c version: the libclang major, the sysroot (package
   versions) or "host", and the target. That makes unpinned output traceable
   without requiring any setup.
3. **Third-party libraries.** If their yield is wanted, add pinned `-dev`
   packages from the same Ubuntu release to `make-sysroot.sh` rather than
   reading host headers. Decide first what their calls become. libc is something
   verifiers model; zlib is not, so its calls should probably be havocked like
   in-file calls.
4. **Angled project headers.** `HeaderIndex` resolves only quoted includes
   (`src/common/include/IncludeIndex.hpp`), but `#include <config.h>`-style
   project headers outnumber host-library includes in this corpus. Resolving
   angled includes against the repo first, then the sysroot, recovers more yield
   than host headers could, and the same on every machine.
5. **Check on a Mac once.** Cross-parsing with `--target` + `--sysroot` is
   host-independent in principle; confirm it on an Apple Silicon machine with
   Homebrew LLVM.
6. **sv-benchmarks Makefiles.** `check.py` requires each task's
   `language_version` to match its directory's `CC.Standard` (default `c99`), so
   upstreamed output must be grouped into one directory per version.
