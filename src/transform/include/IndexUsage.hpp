// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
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

/// Analyses how @p func's body indexes memory; see @c IndexUsage and "Index Usage" in
/// docs/Design.md.
IndexUsage analyzeIndexUsage(const clang::FunctionDecl *func, clang::ASTContext &context);
