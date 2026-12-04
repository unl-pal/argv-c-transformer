// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <tuple>

/**
 * @brief An index that reaches an integer parameter's value plus @c offset, into
 * either a pointer parameter or a constant-size array.
 */
struct IndexLink {
  std::optional<unsigned>
      pointer;        ///< Parameter position of the indexed pointer; unset for an array.
  uint64_t elems = 0; ///< The array's element count.
  int64_t offset = 0;

  bool operator<(const IndexLink &o) const {
    return std::tie(pointer, elems, offset) < std::tie(o.pointer, o.elems, o.offset);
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
 */
class IndexUsageAnalyzer {
public:
  explicit IndexUsageAnalyzer(clang::ASTContext &context);

  /**
   * @brief Collects how @p func's body accesses memory: constant indices into
   * its pointer parameters, and the integer parameters that bound an index into
   * a pointer parameter or a constant-size array, directly, as a @c for loop's
   * limit, or as a library call's length. An index is bounded by constants,
   * integer parameters, @c + and @c - a constant, and the limit of an
   * up-counting @c for loop.
   *
   * Inconclusive when a pointer parameter escapes (assigned, stepped, returned,
   * cast, passed through an indirect call), an index has no recognisable bound,
   * an integer parameter indexes storage of unknown size, or a bounding integer
   * parameter is increased or reassigned; links survive, except for a raised
   * integer, which moves to @c reaching. @c reaching holds every integer
   * parameter written in an index, a pointer offset, an external call alongside
   * a pointer, or the condition of a loop whose body uses one.
   */
  IndexUsage analyze(const clang::FunctionDecl *func) const;

private:
  clang::ASTContext &_Context;
};
