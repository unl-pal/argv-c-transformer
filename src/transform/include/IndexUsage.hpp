// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <algorithm>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>

/// What an access indexes: a pointer param, or a constant-size array of @c elems elements.
struct IndexTarget {
  std::optional<unsigned> pointer; ///< Parameter position; unset for an array.
  uint64_t elems = 0;

  auto operator<=>(const IndexTarget &) const = default;
};

/**
 * @brief The accesses in a function body whose index is bounded by a constant
 * or an integer param; every other access is ignored. Every map is keyed by
 * parameter position.
 */
struct IndexUsage {
  std::map<unsigned, uint64_t> minElems; ///< Elements a pointer's constant indices reach.
  /// Integer param -> each target it indexes -> the largest offset its index reaches past it.
  std::map<unsigned, std::map<IndexTarget, int64_t>> links;
};

/// An integer type an index can be bounded by: not @c bool or an enum.
inline bool isIndexInteger(clang::QualType type) {
  return type->isIntegerType() && !type->isBooleanType() && !type->isEnumeralType();
}

/// Bytes in one element @p pointer points at, the unit of its @c minElems: 1 when unsized.
inline uint64_t elementBytes(clang::QualType pointer, const clang::ASTContext &C) {
  clang::QualType pointee = pointer->getPointeeType();
  if (pointee.isNull() || pointee->isIncompleteType() || pointee->isFunctionType() ||
      !pointee->isConstantSizeType())
    return 1;
  return std::max<int64_t>(C.getTypeSizeInChars(pointee).getQuantity(), 1);
}

/**
 * @brief Analyses how one translation unit's function bodies index memory.
 * File-scope integers with a constant initializer that nothing in the
 * translation unit writes count as constants, and a local that only ever
 * holds a copy of a pointer param counts as that param.
 */
class IndexUsageAnalyzer {
public:
  explicit IndexUsageAnalyzer(clang::ASTContext &context);

  /// How @p func's body indexes memory; see @c IndexUsage and "Index Usage" in docs/Design.md.
  IndexUsage analyze(const clang::FunctionDecl *func) const;

private:
  clang::ASTContext &_Context;
  std::map<const clang::VarDecl *, int64_t> _Fixed; ///< Canonical decl -> its unchanging value.
};
