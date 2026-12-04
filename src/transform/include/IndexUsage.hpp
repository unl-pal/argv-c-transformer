// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <cstdint>
#include <map>
#include <set>
#include <tuple>

/**
 * @brief An index into a pointer parameter that reaches an integer parameter's
 * value plus @c offset.
 */
struct IndexLink {
  unsigned pointer; ///< Parameter position of the indexed pointer.
  int64_t offset;

  bool operator<(const IndexLink &o) const {
    return std::tie(pointer, offset) < std::tie(o.pointer, o.offset);
  }
};

/**
 * @brief How a function body indexes its pointer parameters. Every map is keyed
 * by parameter position.
 */
struct IndexUsage {
  bool conclusive = true; ///< False if some pointer or bounding integer use could not be followed.
  std::map<unsigned, uint64_t> minElems; ///< Elements a pointer's constant indices reach.
  std::set<unsigned> passedToLibrary;    ///< Pointers handed to a library call, which may read on.
  std::map<unsigned, std::set<IndexLink>> links; ///< Integer param -> the indices it bounds.
  std::set<unsigned> reaching; ///< Integer params used near a pointer access (see analyze).
};

/**
 * @brief Analyses how the function bodies of one translation unit index their
 * pointer parameters.
 *
 * File-scope integers with a constant initializer that nothing in the
 * translation unit writes count as constants.
 */
class IndexUsageAnalyzer {
public:
  explicit IndexUsageAnalyzer(clang::ASTContext &context);

  /**
   * @brief Collects how @p func's body indexes its pointer parameters: constant
   * indices, and integer parameters that bound an index directly, as a @c for
   * loop's limit, or as the length argument of a library call. Index bounds may
   * involve loop variables, locals bounded by every value assigned to them,
   * and @c % by a positive constant. A local that only ever holds a copy of a
   * pointer parameter counts as that parameter, and an unresolved call
   * (a @c RecoveryExpr) as a library call.
   *
   * Inconclusive when a pointer escapes (assigned, stepped, returned, cast,
   * passed through an indirect call), an index has no recognisable bound, or a
   * bounding integer parameter is increased or reassigned; links survive, except
   * for a raised integer, which moves to @c reaching. @c reaching holds every
   * integer parameter written in an index, a pointer offset or an external
   * call alongside a pointer parameter, or in the condition of a loop whose body
   * uses one.
   */
  IndexUsage analyze(const clang::FunctionDecl *func) const;

private:
  clang::ASTContext &_Context;
  std::map<const clang::VarDecl *, int64_t> _Fixed; ///< Canonical decl -> its unchanging value.
};
