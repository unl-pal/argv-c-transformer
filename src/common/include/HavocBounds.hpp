// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

/** Where an integer clamp is checked: in @c main before the call, or at each access it bounds. */
enum class ClampSite { Entry, Access };

/**
 * @brief Bounds on synthesized symbolic state, emitted as {@code __HAVOC_*}
 * macros ahead of each transformed file's {@code #include "argv_c_harness.h"}.
 */
struct HavocBounds {
  /** Lower bound on the synthesized main's argc. */
  int argcMin = 1;
  /** Upper bound on the synthesized main's argc. */
  int argcMax = 4;
  /** Buffer size (terminator included) for a havocked C string. */
  int strMax = 16;
  /** Byte size for a havocked opaque-pointer block. */
  int blockMax = 128;
  /** Element count for a havocked pointer to a sized type with no declared bound. */
  int arrayElems = 8;
  /** Pointer levels given storage of their own; 0 bulk-fills typed storage, leaving pointers inside
   * it nondet bytes. */
  unsigned pointerDepth = 1;
  /** Bound integer params that index a pointer param to that pointer's storage via abort(). */
  bool clampIntegers = true;
  /** Also clamp integer params that index a constant-size array (local, global or field) to its
   * length. Ignored without clampIntegers. */
  bool clampFixedArrays = true;
  /** Where clamps are checked. Ignored without clampIntegers. */
  ClampSite clampSite = ClampSite::Entry;
  /** Fill each scalar field with its typed nondet where one exists; false bulk-fills with
   * nondet_memory. Ignored at pointerDepth 0, which always bulk-fills. */
  bool fieldwise = true;
};
