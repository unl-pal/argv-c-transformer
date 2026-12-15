// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "CallClassifier.hpp"

#include "VerifierNames.hpp"

#include <clang/AST/Decl.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <llvm/Support/Casting.h>

namespace {

// True if `text` is exactly one call: parens balanced and closing at the end, with no top-level
// `,` or `;`, which would mean the range spans several macro arguments.
bool isSingleCallText(llvm::StringRef text) {
  int depth = 0;
  bool opened = false;
  for (size_t i = 0; i < text.size(); ++i) {
    char c = text[i];
    if (c == '"' || c == '\'') {
      for (++i; i < text.size() && text[i] != c; ++i)
        if (text[i] == '\\') ++i;
      continue;
    }
    if (c == '(') {
      ++depth;
      opened = true;
    } else if (c == ')') {
      if (--depth < 0) return false;
    } else if ((c == ',' || c == ';') && depth == 0) {
      return false;
    }
  }
  return opened && depth == 0 && text.ends_with(")");
}

// The main-file text spelling call E, if one contiguous run of it can be rewritten: the call as
// written, a whole macro use (`CHECK(v)`), its text in a macro argument (`MAX(f(x), 1)`), or its
// text in one macro's #define body. Rewriting a #define body havocs every expansion of it.
std::optional<clang::CharSourceRange>
rewritableSpelling(const clang::CallExpr *E, clang::ASTContext &C, bool localHeadersInlined) {
  const clang::SourceManager &mgr = C.getSourceManager();
  const clang::LangOptions &langOpts = C.getLangOpts();
  clang::CharSourceRange range = clang::Lexer::makeFileCharRange(
      clang::CharSourceRange::getTokenRange(E->getSourceRange()), mgr, langOpts);
  if (range.isInvalid()) {
    clang::SourceLocation begin = E->getBeginLoc(), end = E->getEndLoc();
    while (begin.isMacroID() && end.isMacroID()) { // walk out of one macro body at a time
      if (mgr.isMacroArgExpansion(begin) || mgr.isMacroArgExpansion(end) ||
          mgr.getFileID(begin) != mgr.getFileID(end))
        return std::nullopt;
      begin = mgr.getImmediateSpellingLoc(begin);
      end = mgr.getImmediateSpellingLoc(end);
    }
    if (begin.isMacroID() || end.isMacroID()) return std::nullopt;
    range = clang::Lexer::makeFileCharRange(clang::CharSourceRange::getTokenRange(begin, end), mgr,
                                            langOpts);
  }
  if (range.isInvalid()) return std::nullopt;
  if (!mgr.isInMainFile(range.getBegin()) &&
      (!localHeadersInlined || mgr.isInSystemHeader(range.getBegin())))
    return std::nullopt;

  bool invalid = false;
  llvm::StringRef text = clang::Lexer::getSourceText(range, mgr, langOpts, &invalid);
  if (invalid || !isSingleCallText(text)) return std::nullopt;
  return range;
}

// True if E passes the address of a writable object holding a pointer (`&p`, a decayed
// `char *arr[N]`). Havocking E drops the callee's writes, leaving that pointer uninitialized.
bool passesPointerHoldingObject(const clang::CallExpr *E, clang::ASTContext &C) {
  for (const clang::Expr *arg : E->arguments()) {
    const clang::Expr *inner = arg->IgnoreParenCasts(); // also strips array-to-pointer decay
    clang::QualType object;
    if (const auto *addrOf = llvm::dyn_cast<clang::UnaryOperator>(inner);
        addrOf && addrOf->getOpcode() == clang::UO_AddrOf)
      object = addrOf->getSubExpr()->getType();
    else if (inner->getType()->isArrayType())
      object = inner->getType();
    if (object.isNull() || C.getBaseElementType(object).isConstQualified()) continue;
    if (holdsPointer(object)) return true;
  }
  return false;
}

// True if @p type names a typedef or tag declared inside a function, which a file-scope helper
// returning it cannot spell.
bool namesBlockScopeType(clang::QualType type) {
  while (!type.isNull()) {
    if (const auto *typedefType = type->getAs<clang::TypedefType>()) // before desugaring past it
      if (typedefType->getDecl()->getDeclContext()->isFunctionOrMethod()) return true;
    if (const clang::TagDecl *tag = type->getAsTagDecl())
      return tag->getDeclContext()->isFunctionOrMethod();
    if (!type->isAnyPointerType() && !type->isArrayType()) return false;
    type = type->isArrayType() ? clang::QualType(type->getPointeeOrArrayElementType(), 0)
                               : type->getPointeeType();
  }
  return false;
}

} // namespace

std::optional<HavocAction> classifyCall(const clang::CallExpr *E, clang::ASTContext &C,
                                        const HavocBounds &havoc, bool localHeadersInlined) {
  clang::SourceManager &mgr = C.getSourceManager();
  if (!mgr.isInMainFile(E->getExprLoc())) return std::nullopt;

  if (const clang::FunctionDecl *callee = E->getDirectCallee()) {
    if (callee->getIdentifier() && callee->getName().starts_with("__VERIFIER_"))
      return std::nullopt;
    if (callee->isImplicit() && callee->getBuiltinID() != 0) // e.g. __builtin_expect: no header
      return std::nullopt;
    if (!callee->isImplicit() && !mgr.isInMainFile(callee->getLocation()) &&
        mgr.isInSystemHeader(callee->getLocation()))
      return std::nullopt;
  }

  // A callee clang could not type (a RecoveryExpr, after a parse error) has no FunctionType, and
  // getCallReturnType reads one unconditionally.
  clang::QualType calleeType = E->getCallee()->getType();
  if (calleeType.isNull() ||
      !(calleeType->isFunctionType() || calleeType->isFunctionPointerType() ||
        calleeType->isBlockPointerType()))
    return HavocAction{HavocAction::Mode::Reject, "", {}, {}};
  if (passesPointerHoldingObject(E, C)) return HavocAction{HavocAction::Mode::Reject, "", {}, {}};

  clang::QualType returnType = E->getCallReturnType(C);
  if (returnType.isNull() || returnType.getTypePtrOrNull() == nullptr) return std::nullopt;

  HavocAction action{HavocAction::Mode::Reject, "", {}, {}};
  if (returnType->isVoidType()) {
    action.mode = HavocAction::Mode::Erase;
  } else if (std::optional<std::string> suffix = verifierSuffixForType(returnType)) {
    action.mode = HavocAction::Mode::Inline;
    action.replacement = "__VERIFIER_nondet_" + *suffix + "()";
  } else if (returnType->isAnyPointerType() && !namesBlockScopeType(returnType)) {
    PointerPlan plan = planPointer(returnType, mgr, havoc,
                                   localHeadersInlined); // storage/placement are the caller's job
    if (plan.viable) {
      action.mode = HavocAction::Mode::Pointer;
      action.plan = plan;
    }
  }
  // Otherwise an aggregate return: no expression-position nondet equivalent. Reject rather
  // than leave the real call in place — the callee may have no definition in
  // the output at all (a header-closure prototype, or a filter-rejected
  // sibling), and even when it does, leaving the call real breaks the
  // intraprocedural guarantee every other havocked call gives.
  if (action.mode == HavocAction::Mode::Reject) return action;

  if (!E->getBeginLoc().isMacroID() && !E->getEndLoc().isMacroID()) {
    action.text = clang::CharSourceRange::getTokenRange(E->getSourceRange());
    return action;
  }
  std::optional<clang::CharSourceRange> spelling = rewritableSpelling(E, C, localHeadersInlined);
  if (!spelling) return HavocAction{HavocAction::Mode::Reject, "", {}, {}};
  action.text = *spelling;
  return action;
}
