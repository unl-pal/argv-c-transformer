// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "include/RemoveVisitor.hpp"

#include "BodyStrip.hpp"

#include <clang/AST/Stmt.h>

RemoveVisitor::RemoveVisitor(clang::Rewriter &rewriter,
                             std::shared_ptr<std::vector<std::string>> toRemove)
    : _Mgr(rewriter.getSourceMgr()), _Rewriter(rewriter), _ToRemove(toRemove) {}

bool RemoveVisitor::VisitFunctionDecl(clang::FunctionDecl *D) {
  if (!_Mgr.isInMainFile(D->getLocation())) return true;

  if (D->doesThisDeclarationHaveABody() && !bodyIsMacroExpanded(D)) {
    for (const std::string &name : *_ToRemove) {
      if (name == D->getNameAsString()) {
        stripBody(_Rewriter, D);
        break;
      }
    }
  }
  return true;
}
