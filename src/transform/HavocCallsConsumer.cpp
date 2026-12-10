// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "HavocCallsConsumer.hpp"
#include "HavocCallsVisitor.hpp"

#include "DebugLog.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <llvm/Support/Casting.h>

HavocCallsConsumer::HavocCallsConsumer(std::shared_ptr<std::set<std::string>> discardedFunctions,
                                       std::shared_ptr<std::set<std::string>> neededFwdDecls,
                                       clang::Rewriter &rewriter, HavocBounds havoc,
                                       std::shared_ptr<EditedRanges> edited)
    : _DiscardedFunctions(discardedFunctions), _NeededFwdDecls(neededFwdDecls), _Rewriter(rewriter),
      _Havoc(havoc), _Edited(edited) {}

void HavocCallsConsumer::HandleTranslationUnit(clang::ASTContext &Context) {
  HavocCallsVisitor Visitor(&Context, _NeededFwdDecls, _Rewriter, _Havoc, _Edited);
  Visitor.TraverseDecl(Context.getTranslationUnitDecl());

  // Strip any function whose body collapsed entirely to no-ops, or that
  // contains a call the visitor could not havoc (its callee may have no
  // definition anywhere in the output).
  clang::SourceManager &mgr = Context.getSourceManager();
  for (clang::Decl *decl : Context.getTranslationUnitDecl()->decls()) {
    const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!func || !mgr.isInMainFile(func->getLocation())) continue;
    if (!func->doesThisDeclarationHaveABody())
      continue; // an alias/ifunc decl is a bodiless definition
    bool macroDefined = func->getLocation().isMacroID();
    bool tainted = Visitor.tainted().count(func) != 0;
    if (!tainted && (macroDefined || !Visitor.isNoOp(func->getBody()))) continue;
    debugLog(2, "[transform] " + func->getNameAsString() +
                    (tainted ? " contains an unhavockable call; discarded"
                             : " body collapsed entirely to no-ops"));
    clang::SourceRange bodyRange = func->getBody()->getSourceRange();
    if (bodyRange.isValid() && !macroDefined) // a macro-expanded body can't be rewritten
      _Rewriter.ReplaceText(bodyRange, ";");
    _DiscardedFunctions->insert(func->getNameAsString());
  }
}
