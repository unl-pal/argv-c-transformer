// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>
#include <llvm/ADT/STLFunctionalExtras.h>
#include <map>
#include <optional>
#include <vector>

/** An lvalue naming a variable or a member chain within one (`v`, `s.a.b`, `s->buf`). */
struct StoreTarget {
  const clang::VarDecl *base;
  std::vector<const clang::FieldDecl *> fields; // member path from base to the lvalue
  bool operator==(const StoreTarget &) const = default;
};

/** A plain `=` or a variable's initializer. */
struct Store {
  StoreTarget target;
  const clang::Expr *value;
};

/** The lvalue @p E names, looking through parens and casts; nullopt for anything else. */
std::optional<StoreTarget> lvalueTarget(const clang::Expr *E);

/**
 * @brief Every store in @p body to an lvalue @c lvalueTarget recognises, flow-insensitively.
 * Subtrees for which @p skip returns true are not searched.
 */
std::vector<Store> collectStores(
    const clang::Stmt *body,
    llvm::function_ref<bool(const clang::Stmt *)> skip = [](const clang::Stmt *) { return false; });

/** @p seeds plus every lvalue whose value is copied into one of them, transitively. */
std::vector<StoreTarget> copySources(const std::vector<Store> &stores,
                                     std::vector<StoreTarget> seeds);

/**
 * @brief Local variables that only ever hold a copy of one of @p roots: every store to one copies
 * a root or another such local, with the same type as that root. Maps each to its root.
 *
 * Only plain stores are seen; increments, compound assignments and taking the address are the
 * caller's to rule out.
 */
std::map<const clang::VarDecl *, const clang::VarDecl *>
exclusiveCopies(const std::vector<Store> &stores, const std::vector<const clang::VarDecl *> &roots);
