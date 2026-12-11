// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Lex/Lexer.h>
#include <clang/Rewrite/Core/Rewriter.h>

/**
 * @brief True if @p func's body is spelled by a macro expansion, so the Rewriter can't edit it.
 * A macro-spelled name alone (`#define f impl_f`) leaves the body as ordinary text.
 */
inline bool bodyIsMacroExpanded(const clang::FunctionDecl *func) {
  return func->getBody() && func->getBody()->getBeginLoc().isMacroID();
}

/**
 * @brief Rewrites a function definition into a declaration by replacing its body with `;`.
 *
 * A K&R definition with parameters becomes `f();` instead, since its identifier list and
 * parameter declarations are only legal before a body; the return type survives either way.
 * Does nothing if the replaced range isn't contiguous file text (e.g. it ends inside a macro).
 */
inline void stripBody(clang::Rewriter &rewriter, const clang::FunctionDecl *func) {
  clang::SourceRange range = func->getBody()->getSourceRange();
  llvm::StringRef replacement = ";";
  if (!func->hasWrittenPrototype() && func->getNumParams() > 0)
    if (clang::FunctionTypeLoc loc = func->getFunctionTypeLoc()) {
      range.setBegin(loc.getLParenLoc());
      replacement = "();";
    }
  clang::CharSourceRange chars =
      clang::Lexer::makeFileCharRange(clang::CharSourceRange::getTokenRange(range),
                                      rewriter.getSourceMgr(), rewriter.getLangOpts());
  if (chars.isValid()) rewriter.ReplaceText(chars, replacement);
}
