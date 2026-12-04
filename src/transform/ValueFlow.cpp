// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "ValueFlow.hpp"

#include <llvm/Support/Casting.h>
#include <algorithm>
#include <set>

std::optional<StoreTarget> lvalueTarget(const clang::Expr *E) {
  if (!E) return std::nullopt;
  E = E->IgnoreParenCasts();
  std::vector<const clang::FieldDecl *> fields;
  while (const auto *member = llvm::dyn_cast<clang::MemberExpr>(E)) {
    const auto *field = llvm::dyn_cast<clang::FieldDecl>(member->getMemberDecl());
    if (!field) return std::nullopt;
    fields.insert(fields.begin(), field);
    E = member->getBase()->IgnoreParenCasts();
  }
  const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E);
  const auto *var = ref ? llvm::dyn_cast<clang::VarDecl>(ref->getDecl()) : nullptr;
  if (!var) return std::nullopt;
  return StoreTarget{var->getCanonicalDecl(), std::move(fields)};
}

std::vector<Store> collectStores(const clang::Stmt *body,
                                 llvm::function_ref<bool(const clang::Stmt *)> skip) {
  std::vector<Store> stores;
  std::vector<const clang::Stmt *> work{body};
  while (!work.empty()) {
    const clang::Stmt *S = work.back();
    work.pop_back();
    if (!S || skip(S)) continue;
    if (const auto *assign = llvm::dyn_cast<clang::BinaryOperator>(S)) {
      if (assign->getOpcode() == clang::BO_Assign)
        if (std::optional<StoreTarget> lhs = lvalueTarget(assign->getLHS()))
          stores.push_back({std::move(*lhs), assign->getRHS()});
    } else if (const auto *declStmt = llvm::dyn_cast<clang::DeclStmt>(S)) {
      for (const clang::Decl *D : declStmt->decls())
        if (const auto *var = llvm::dyn_cast<clang::VarDecl>(D))
          if (var->getInit()) stores.push_back({{var->getCanonicalDecl(), {}}, var->getInit()});
    }
    for (const clang::Stmt *child : S->children())
      work.push_back(child);
  }
  return stores;
}

std::vector<StoreTarget> copySources(const std::vector<Store> &stores,
                                     std::vector<StoreTarget> seeds) {
  auto has = [&](const StoreTarget &t) {
    return std::find(seeds.begin(), seeds.end(), t) != seeds.end();
  };
  for (bool grew = true; grew;) {
    grew = false;
    for (const Store &store : stores) {
      if (!has(store.target)) continue;
      std::optional<StoreTarget> source = lvalueTarget(store.value);
      if (source && !has(*source)) {
        seeds.push_back(std::move(*source));
        grew = true;
      }
    }
  }
  return seeds;
}

std::map<const clang::VarDecl *, const clang::VarDecl *>
exclusiveCopies(const std::vector<Store> &stores,
                const std::vector<const clang::VarDecl *> &roots) {
  std::map<const clang::VarDecl *, std::vector<const clang::Expr *>> values;
  for (const Store &store : stores)
    if (store.target.fields.empty() && store.target.base->isLocalVarDecl())
      values[store.target.base].push_back(store.value);
  std::set<const clang::VarDecl *> isRoot;
  for (const clang::VarDecl *root : roots)
    isRoot.insert(root->getCanonicalDecl());

  std::map<const clang::VarDecl *, const clang::VarDecl *> rootOf;
  for (bool grew = true; grew;) {
    grew = false;
    for (const auto &[var, written] : values) {
      if (rootOf.count(var) || isRoot.count(var)) continue;
      const clang::VarDecl *common = nullptr;
      bool all = true;
      for (const clang::Expr *value : written) {
        std::optional<StoreTarget> source = lvalueTarget(value);
        const clang::VarDecl *root = nullptr;
        if (source && source->fields.empty()) {
          if (isRoot.count(source->base)) root = source->base;
          else if (auto found = rootOf.find(source->base); found != rootOf.end())
            root = found->second;
        }
        if (!root || (common && root != common)) {
          all = false;
          break;
        }
        common = root;
      }
      if (all && common &&
          var->getType().getCanonicalType().getUnqualifiedType() ==
              common->getType().getCanonicalType().getUnqualifiedType()) {
        rootOf[var] = common;
        grew = true;
      }
    }
  }
  return rootOf;
}
