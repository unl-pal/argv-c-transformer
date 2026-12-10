// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "HavocBounds.hpp"
#include "HavocCallsVisitor.hpp"
#include "HavocPolicy.hpp"
#include "IndexUsage.hpp"

#include <clang/AST/ASTConsumer.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <memory>
#include <set>
#include <string>
#include <vector>

/**
 * @brief ASTConsumer that generates the benchmark entry point.
 *
 * Inserts the {@code __HAVOC_*} bound macros and the
 * {@code #include "argv_c_harness.h"} prelude every transformed file needs
 *
 * Any pre-existing {@code main} (including its forward declarations) is renamed
 * to {@code original_main}, then a fresh {@code int main(void)} is appended that
 * calls every function defined in the file with {@code __VERIFIER_nondet_*}
 * arguments, each call and its setup in its own top-level block.
 */
class MainGenConsumer : public clang::ASTConsumer {
public:
  /**
   * @brief Constructs the consumer with the shared pipeline state.
   *
   * @param discardedFunctions Names of functions {@code HavocCallsConsumer}
   *        stripped to a bare declaration (no-op body, or an unhavockable
   *        call); these are not harnessed.
   * @param neededFwdDecls Output set; file-scope forward declarations a
   *        harnessed pointer parameter's prototype-scope struct tag needs,
   *        shared with {@code HavocCallsVisitor}. Emitted into the same
   *        prelude as the __HAVOC_* macros.
   * @param rewriter       Shared rewriter for modifying the source buffer.
   * @param havoc          Bounds emitted as the __HAVOC_* macro definitions
   *                       ahead of the argv_c_harness.h #include.
   * @param edited         Ranges havocking replaced or erased; no access inside one is guarded.
   */
  MainGenConsumer(std::shared_ptr<std::set<std::string>> discardedFunctions,
                  std::shared_ptr<std::set<std::string>> neededFwdDecls, clang::Rewriter &rewriter,
                  const HavocBounds &havoc, std::shared_ptr<const EditedRanges> edited);

  /**
   * @brief Renames an existing {@code main} and appends the generated harness main.
   *
   * Iterates all declarations in the translation unit, collecting functions with
   * definitions. Each is harnessed according to its signature: primitive-param
   * functions get {@code __VERIFIER_nondet_*} arguments, {@code main} is
   * delegated to {@code genMainHarness}, and unsupported/variadic functions are
   * skipped. A bodyless in-file function (the filter stripped it) is dropped
   * too, unless it's still referenced as a value rather than only as a
   * havocked call's callee.
   *
   * @param Context The AST context for the translation unit being transformed.
   */
  void HandleTranslationUnit(clang::ASTContext &Context) override;

private:
  /**
   * @brief A synthesized call: setup statements plus the argument list.
   */
  struct HarnessCall {
    std::string prologue; ///< Indented, newline-terminated statements before the call.
    std::string args;     ///< Comma-separated argument expressions.
    bool viable = false;  ///< False means the function cannot be harnessed at all.
  };

  /**
   * @brief Synthesizes arguments for one call to an arbitrary function.
   *
   * Primitive parameters become {@code __VERIFIER_nondet_*()} calls; pointer
   * parameters are classified by {@code planPointer} and rendered by
   * {@code renderPointerStorage} as stack storage filled with
   * {@code __VERIFIER_nondet_memory}. Storage sizes and integer clamps follow
   * {@code analyzeIndexUsage}.
   *
   * @param func    The function to synthesize a call for.
   * @param Context The AST context, for the SourceManager (telling types that
   *                survive into the output from those defined only in a stripped
   *                header).
   * @return The call; check {@code viable} before using it.
   */
  HarnessCall genCallHarness(const clang::FunctionDecl *func, clang::ASTContext &Context);

  /**
   * @brief Aborts before each access in @p func whose index @p usage links to an integer param,
   * when the index would leave its target: a statement ahead of the enclosing statement where the
   * access is always evaluated, else a @c __HAVOC_GUARD around the index.
   */
  void guardAccesses(const clang::FunctionDecl *func, const IndexUsage &usage,
                     const std::vector<PointerPlan> &plans, clang::ASTContext &Context);

  /**
   * @brief Builds the harness body that invokes the renamed {@code original_main}.
   *
   * Synthesizes a nondet, bounded {@code argc} from {@code __HAVOC_ARGC()} and
   * a matching havocked {@code argv} from {@code __havoc_argv_fill()}, both
   * helpers defined in argv_c_harness.h.
   *
   * @param mainFn The original {@code main} FunctionDecl (already renamed in
   *               the rewriter output).
   * @return C statements (indented, newline-terminated) to splice into the
   *         generated {@code main} body.
   */
  std::string genMainHarness(const clang::FunctionDecl *mainFn);

  /**
   * @brief Finds every in-file function named outside a direct in-file call and
   * outside a discarded body (e.g. as a function pointer), so its declaration must survive.
   *
   * @return Decls of those functions.
   */
  static std::set<const clang::FunctionDecl *>
  collectNonCallReferences(clang::ASTContext &Context,
                           const std::set<std::string> &discardedFunctions);

  /// One harness entry as its own block, so verify can split main on top-level statements.
  static std::string harnessBlock(const std::string &statements);

  std::shared_ptr<std::set<std::string>> _DiscardedFunctions;
  std::shared_ptr<std::set<std::string>> _NeededFwdDecls;
  clang::Rewriter &_Rewriter;
  unsigned _LocalCounter = 0;
  HavocBounds _Havoc;
  std::shared_ptr<const EditedRanges> _Edited;
};
