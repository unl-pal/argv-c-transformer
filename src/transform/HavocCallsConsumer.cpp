// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "HavocCallsConsumer.hpp"
#include "HavocCallsVisitor.hpp"

#include "BodyStrip.hpp"
#include "DebugLog.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <llvm/Support/Casting.h>

namespace {

// The start of the comment lines directly above @p loc, so text inserted there stays above a
// function's leading comment; @p loc itself when none is, or when @p loc does not begin its line.
clang::SourceLocation aboveLeadingComments(clang::SourceLocation loc,
                                           const clang::SourceManager &mgr) {
  auto [file, offset] = mgr.getDecomposedLoc(loc);
  llvm::StringRef buf = mgr.getBufferData(file);
  auto lineStart = [&](size_t pos) { // rfind searches strictly before pos
    size_t nl = buf.rfind('\n', pos);
    return nl == llvm::StringRef::npos ? 0 : nl + 1;
  };
  size_t start = lineStart(offset);
  if (!buf.slice(start, offset).trim().empty()) return loc;
  while (start > 0) {
    size_t prev = lineStart(start - 1);
    llvm::StringRef line = buf.slice(prev, start).trim();
    if (line.ends_with("*/")) { // before `//`: a block comment's lines may start with `//`
      size_t close = buf.take_front(start).rfind("*/");
      size_t open = buf.take_front(close).rfind("/*");
      if (open == llvm::StringRef::npos || !buf.slice(lineStart(open), open).trim().empty()) break;
      start = lineStart(open);
    } else if (line.starts_with("//")) {
      start = prev;
    } else {
      break;
    }
  }
  return loc.getLocWithOffset(static_cast<int>(start) - static_cast<int>(offset));
}

} // namespace

HavocCallsConsumer::HavocCallsConsumer(std::shared_ptr<std::set<std::string>> discardedFunctions,
                                       std::shared_ptr<std::set<std::string>> neededFwdDecls,
                                       clang::Rewriter &rewriter, HavocBounds havoc)
    : _DiscardedFunctions(discardedFunctions), _NeededFwdDecls(neededFwdDecls), _Rewriter(rewriter),
      _Havoc(havoc) {}

void HavocCallsConsumer::HandleTranslationUnit(clang::ASTContext &Context) {
  HavocCallsVisitor Visitor(&Context, _NeededFwdDecls, _Rewriter, _Havoc);
  Visitor.TraverseDecl(Context.getTranslationUnitDecl());

  // Strip any function whose body collapsed entirely to no-ops, or that
  // contains a call the visitor could not havoc (its callee may have no
  // definition anywhere in the output).
  clang::SourceManager &mgr = Context.getSourceManager();
  std::set<const clang::FunctionDecl *> stripped;
  for (clang::Decl *decl : Context.getTranslationUnitDecl()->decls()) {
    const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!func || !mgr.isInMainFile(func->getLocation())) continue;
    if (!func->doesThisDeclarationHaveABody())
      continue; // an alias/ifunc decl is a bodiless definition
    bool macroDefined = bodyIsMacroExpanded(func);
    bool tainted = Visitor.tainted().count(func) != 0;
    if (!tainted && (macroDefined || !Visitor.isNoOp(func->getBody()))) continue;
    debugLog(2, "[transform] " + func->getNameAsString() +
                    (tainted ? " contains an unhavockable call; discarded"
                             : " body collapsed entirely to no-ops"));
    if (!macroDefined) { // a macro-expanded body can't be rewritten, so its calls stay
      stripBody(_Rewriter, func);
      stripped.insert(func);
    }
    _DiscardedFunctions->insert(func->getNameAsString());
  }

  // A helper goes right before its caller, where every type it names is already declared, and
  // only if its call survived: pruning may have erased the call, or stripping its whole caller.
  for (const HavocHelper &helper : Visitor.helpers()) {
    clang::CharSourceRange range = mgr.getExpansionRange(helper.caller->getSourceRange());
    if (helper.spelledInCaller &&
        (stripped.count(helper.caller) ||
         _Rewriter.getRewrittenText(range).find(helper.name + "()") == std::string::npos))
      continue;
    _Rewriter.InsertText(aboveLeadingComments(range.getBegin(), mgr), helper.definition,
                         /*InsertAfter=*/true);
  }
}
