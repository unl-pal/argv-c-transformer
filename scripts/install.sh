#!/bin/sh

# SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
#
# SPDX-License-Identifier: Apache-2.0

# No-fuss install, pinned to SV-COMP's environment by default: builds argv-c against
# Clang 20 and fetches the pinned system headers (scripts/make-sysroot.sh), which
# argv-c then finds on its own. Uses cmake, ninja and Clang 20 if already present,
# else installs them via apt (Debian/Ubuntu) or Homebrew (macOS); on apt it also
# installs the tools the header fetch needs (curl, binutils, zstd) when missing. Where neither can
# provide Clang 20, it builds with the newest Clang 20+ on PATH and warns.
#
# Usage: ./scripts/install.sh [--prefix <dir>] [--any-clang] [--no-sysroot]
#   --any-clang   accept any Clang 20+ on PATH instead of looking for exactly 20
#   --no-sysroot  skip the pinned headers; argv-c then uses the host's (with a warning)

set -eu

usage() {
  sed -n 's/^# \{0,1\}//; /^Usage:/,/--no-sysroot/p' "$0"
}

prefix=""
want_clang20=1
want_sysroot=1
while [ $# -gt 0 ]; do
  case "$1" in
    --prefix)
      prefix="${2:?--prefix requires a directory}"
      case "$prefix" in /*) ;; *) prefix="$PWD/$prefix" ;; esac # before the cd below
      shift 2
      ;;
    --any-clang) want_clang20=0; shift ;;
    --no-sysroot) want_sysroot=0; shift ;;
    --clang20) want_clang20=1; shift ;; # the default; kept so older commands still work
    --sysroot) want_sysroot=1; shift ;; # likewise
    -h | --help) usage; exit 0 ;;
    *) echo "error: unknown option '$1'" >&2; usage >&2; exit 1 ;;
  esac
done

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$REPO_ROOT"

os="$(uname -s)"

have_tools() {
  command -v cmake >/dev/null 2>&1 && command -v ninja >/dev/null 2>&1
}

# Major version of the clang in directory $1 (or on PATH if empty), or nothing.
clang_major() {
  "${1:+$1/}clang" -dumpversion 2>/dev/null | cut -d. -f1
}

configure_extra=""

# Builds with the clang/clang++ in directory $1, or on PATH if empty.
use_toolchain() {
  dir="$1"
  export CC="${dir:+$dir/}clang"
  export CXX="${dir:+$dir/}clang++"
  [ -n "$dir" ] && export PATH="$dir:$PATH"
  if command -v llvm-config >/dev/null 2>&1; then
    configure_extra="-DLLVM_DIR=$(llvm-config --cmakedir)"
  fi
  if [ "$os" = "Darwin" ]; then
    configure_extra="$configure_extra -DCMAKE_OSX_SYSROOT=$(xcrun --show-sdk-path)"
  fi
  echo "==> Using toolchain: $(command -v "$CC") (clang $(clang_major "$dir"))"
}

# An installed Clang 20 that isn't first on PATH (apt's llvm-20, Homebrew's llvm@20).
clang20_dir() {
  for dir in /usr/lib/llvm-20/bin \
    "$(command -v brew >/dev/null 2>&1 && brew --prefix llvm@20 2>/dev/null)/bin"; do
    [ "$(clang_major "$dir")" = 20 ] && { echo "$dir"; return 0; }
  done
  return 1
}

print_missing() {
  echo "error: missing prerequisites (need cmake, ninja, and clang/LLVM 20 or newer)." >&2
  echo "This script only knows how to install them automatically on Debian/Ubuntu (apt) and macOS (Homebrew)." >&2
  echo "See README.md's Build and Reproducibility sections for manual instructions on '$os'." >&2
}

path_major="$(clang_major "")"
if have_tools && [ -n "$path_major" ] && [ "$path_major" -ge 20 ] 2>/dev/null &&
  { [ "$want_clang20" = 0 ] || [ "$path_major" = 20 ]; }; then
  use_toolchain ""
elif have_tools && [ "$want_clang20" = 1 ] && dir="$(clang20_dir)"; then
  use_toolchain "$dir"
elif [ "$os" = Linux ] && command -v apt-get >/dev/null 2>&1; then
  echo "==> Installing LLVM/Clang 20 toolchain via apt"
  sudo apt-get update
  sudo apt-get install -y cmake ninja-build \
    clang-20 libclang-20-dev libclang-cpp20-dev llvm-20-dev lld-20 \
    zlib1g-dev libzstd-dev libedit-dev
  use_toolchain /usr/lib/llvm-20/bin
elif [ "$os" = Darwin ] && command -v brew >/dev/null 2>&1; then
  formula=llvm@20
  [ "$want_clang20" = 0 ] && formula=llvm
  echo "==> Installing LLVM/Clang toolchain via Homebrew ($formula)"
  brew install cmake ninja "$formula" lld
  use_toolchain "$(brew --prefix "$formula")/bin"
elif have_tools && [ -n "$path_major" ] && [ "$path_major" -ge 20 ] 2>/dev/null; then
  echo "warning: Clang 20 isn't available here, so argv-c is built with clang $path_major." >&2
  echo "Benchmarks may differ from the pinned SV-COMP setup (see README.md's Reproducibility section)." >&2
  use_toolchain ""
else
  print_missing
  exit 1
fi

echo "==> Configuring"
# shellcheck disable=SC2086
cmake -B build -S . -G Ninja $configure_extra

echo "==> Building"
ninja -C build

echo "==> Installing argv-c"
if [ -n "$prefix" ]; then
  cmake --install build --prefix "$prefix"
else
  sudo cmake --install build
fi

# The sysroot is kept in the repo, where the build-tree binaries (./build/filter etc.) look
# for it, and copied beside the installed argv-c.
sysroot_dir=""
if [ "$want_sysroot" = 1 ]; then
  install_prefix="${prefix:-$(sed -n 's/^CMAKE_INSTALL_PREFIX:PATH=//p' build/CMakeCache.txt)}"
  sysroot_dir="$install_prefix/share/argv-c/sysroot/ubuntu-24.04-amd64"
  repo_sysroot="$REPO_ROOT/sysroot/ubuntu-24.04-amd64"
  if [ ! -d "$repo_sysroot" ]; then
    echo "==> Fetching pinned sysroot"
    if command -v apt-get >/dev/null 2>&1 &&
      ! { command -v curl && command -v ar && command -v zstd; } >/dev/null 2>&1; then
      sudo apt-get install -y curl binutils zstd
    fi
    bash scripts/make-sysroot.sh "$repo_sysroot"
  fi
  if [ -d "$sysroot_dir" ]; then
    echo "==> Pinned sysroot already present at $sysroot_dir"
  elif [ -n "$prefix" ]; then
    mkdir -p "$(dirname "$sysroot_dir")"
    cp -R "$repo_sysroot" "$sysroot_dir"
  else
    sudo mkdir -p "$(dirname "$sysroot_dir")"
    sudo cp -R "$repo_sysroot" "$sysroot_dir"
  fi
fi

echo "==> Done. Verifying argv-c runs:"
if [ -n "$prefix" ]; then
  "$prefix/bin/argv-c" || true
else
  argv-c || true
fi

if [ -n "$sysroot_dir" ]; then
  echo
  echo "Pinned sysroot at $sysroot_dir (and $repo_sysroot for ./build binaries);"
  echo "argv-c uses it automatically (sysroot=host opts out)."
else
  echo
  echo "No pinned sysroot installed (--no-sysroot): argv-c uses the host's system headers and"
  echo "warns that benchmarks may differ from SV-COMP's. Rerun without --no-sysroot to fetch it."
fi
