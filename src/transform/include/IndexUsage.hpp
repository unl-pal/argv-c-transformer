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
#include <set>

/// What an access indexes: a pointer param, or a constant-size array of @c elems elements.
struct IndexTarget {
  std::optional<unsigned> pointer; ///< Parameter position; unset for an array.
  uint64_t elems = 0;

  auto operator<=>(const IndexTarget &) const = default;
};

/// An index that reaches an integer parameter's value plus @c offset.
struct IndexLink {
  IndexTarget target;
  int64_t offset = 0;

  auto operator<=>(const IndexLink &) const = default;
};

/**
 * @brief How a function body indexes memory. Every map is keyed by parameter
 * position.
 */
struct IndexUsage {
  bool conclusive = true; ///< False if some pointer or bounding integer use could not be followed.
  std::map<unsigned, uint64_t> minElems; ///< Elements a pointer's constant indices reach.
  std::set<unsigned> passedToLibrary;    ///< Pointers handed to a library call, which may read on.
  std::map<unsigned, std::set<IndexLink>> links; ///< Integer param -> the indices it bounds.
  std::set<unsigned> reaching;                   ///< Integer params used near a pointer access.
};

/// An integer type an index can be bounded by: not @c bool or an enum.
inline bool isIndexInteger(clang::QualType type) {
  return type->isIntegerType() && !type->isBooleanType() && !type->isEnumeralType();
}

/// Analyses how @p func's body indexes memory; see @c IndexUsage and "Index Usage" in
/// docs/Design.md.
IndexUsage analyzeIndexUsage(const clang::FunctionDecl *func, clang::ASTContext &context);
