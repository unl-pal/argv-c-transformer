// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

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
  unsigned pointerDepth = 2;
  /** Bound integer params that index a pointer param to that pointer's storage via abort(). */
  bool clampIntegers = true;
  /** Also clamp integer params that index a constant-size array (local, global or field) to its
   * length. Ignored without clampIntegers. */
  bool clampFixedArrays = true;
  /** Fill each scalar field with its typed nondet where one exists; false bulk-fills with
   * nondet_memory. Ignored at pointerDepth 0, which always bulk-fills. */
  bool fieldwise = true;
  /** Give storage whose elements are pointers one more element, set to NULL, past the ones
   * counted and clamped against, for code that walks to a NULL sentinel. Ignored at pointerDepth 0.
   */
  bool nullTerminatePointerArrays = true;
  /** Nodes along a chain of self-referencing pointers (a list's next); the pointer past the last
   * is NULL. 0 leaves a recursive type unharnessed. Each node restarts its record's pointerDepth.
   */
  unsigned recursionDepth = 3;
  /** Give each node one element rather than __HAVOC_ARRAY_ELEMS, so a list is a chain. */
  bool recursiveSingleNode = true;
};
