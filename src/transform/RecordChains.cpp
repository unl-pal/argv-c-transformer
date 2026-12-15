// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "RecordChains.hpp"

#include <clang/AST/Expr.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <llvm/Support/Casting.h>
#include <algorithm>
#include <set>
#include <vector>

namespace {

// The record @p base points to, as a definition, or null.
const clang::RecordDecl *pointeeRecord(const clang::Expr *base) {
  const clang::RecordDecl *record =
      base->getType()->getPointeeOrArrayElementType()->getAsRecordDecl();
  return record ? record->getDefinition() : nullptr;
}

// Nodes dereferenced through a repeated record by the access chain ending at @p access.
unsigned chainNodes(const clang::MemberExpr *access) {
  std::vector<const clang::RecordDecl *> records;
  const clang::Expr *e = access;
  while (true) {
    e = e->IgnoreParenImpCasts();
    const clang::Expr *derefed = nullptr; // the pointer a step dereferences
    if (const auto *member = llvm::dyn_cast<clang::MemberExpr>(e)) {
      const clang::Expr *base = member->getBase()->IgnoreParenImpCasts();
      if (member->isArrow()) derefed = base;
      else if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(base);
               unary && unary->getOpcode() == clang::UO_Deref)
        derefed = unary->getSubExpr(); // (*n).next
      else if (const auto *subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(base))
        derefed = subscript->getBase(); // n[1].next
      if (derefed) {
        if (const clang::RecordDecl *record = pointeeRecord(derefed)) records.push_back(record);
        e = derefed;
      } else {
        e = base;
      }
    } else if (const auto *subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(e)) {
      e = subscript->getBase(); // n->kids[0]->v
    } else {
      break;
    }
  }
  std::set<const clang::RecordDecl *> distinct(records.begin(), records.end());
  size_t repeats = records.size() - distinct.size();
  return repeats == 0 ? 0 : static_cast<unsigned>(repeats) + 1;
}

class ChainVisitor : public clang::RecursiveASTVisitor<ChainVisitor> {
public:
  unsigned longest = 0;

  bool VisitMemberExpr(clang::MemberExpr *E) {
    longest = std::max(longest, chainNodes(E)); // a prefix of a longer chain counts less
    return true;
  }
};

} // namespace

unsigned longestRecordChain(const clang::FunctionDecl *func) {
  if (!func || !func->hasBody()) return 0;
  ChainVisitor visitor;
  visitor.TraverseStmt(func->getBody());
  return visitor.longest;
}

HavocBounds withRecordChainFloor(HavocBounds havoc, const clang::FunctionDecl *func) {
  if (havoc.recursionDepth > 0)
    havoc.recursionDepth = std::max(havoc.recursionDepth, longestRecordChain(func));
  return havoc;
}
