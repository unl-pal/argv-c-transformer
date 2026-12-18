// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "HavocPolicy.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

/** An lvalue naming a variable or a path within one (`v`, `s.a.b`, `s->buf`, `a[i]`, `*p`). */
struct StoreTarget {
  const clang::VarDecl *base;
  std::vector<const clang::FieldDecl *> fields; // path from base; null = any element or `*`
  bool operator==(const StoreTarget &) const = default;
};

/** How one call is havocked. */
struct HavocAction {
  enum class Mode { Erase, Inline, Pointer, Reject } mode;
  std::string replacement;     // Inline only.
  PointerPlan plan;            // Pointer only.
  clang::CharSourceRange text; // Inline, and Erase inside a macro: the file text to replace.
};

/** A generated file-scope function standing in for one havocked pointer-returning call. */
struct HavocHelper {
  const clang::FunctionDecl *caller; ///< The function whose call it replaces.
  std::string name;
  std::string definition;
  bool spelledInCaller; ///< False when the call was rewritten in a #define body outside caller.
};

/**
 * @brief Havocs every in-file function call so bodies become intraprocedural.
 *
 * Primitive returns -> {@code __VERIFIER_nondet_<type>()} inline; pointer
 * returns -> a call to a generated {@code __havoc_ret<N>()} helper returning
 * fresh storage (see {@code helpers}); void and discarded pointer
 * returns dropped; aggregate returns rejected. Dropped calls are marked
 * no-op, and enclosing loops/branches that become side-effect-free no-ops are
 * pruned.
 */
class HavocCallsVisitor : public clang::RecursiveASTVisitor<HavocCallsVisitor> {
public:
  /**
   * @param C               AST context, used for return-type resolution and source manager access.
   * @param neededFwdDecls  Output set; file-scope forward declarations (e.g. "struct Rect")
   *                        needed by a prototype-scope struct tag a havocked pointer casts to.
   * @param rewriter        Shared rewriter for modifying the source buffer.
   * @param havoc           Passed to {@code planPointer} for pointer-returning calls.
   */
  HavocCallsVisitor(clang::ASTContext *C, std::shared_ptr<std::set<std::string>> neededFwdDecls,
                    clang::Rewriter &rewriter, HavocBounds havoc);

  /**
   * @brief Havocs a call if it should be (in-file, non-library, non-verifier). A call inside a
   * macro is rewritten where it is spelled; one with no rewritable spelling taints its function.
   * @param E The call expression being visited.
   * @return false to stop traversal, true to continue.
   */
  bool VisitCallExpr(clang::CallExpr *E);

  /**
   * @brief Decides whether to descend into a call's arguments before handling it to
   * avoid nested calls being havocked
   *
   * @param E The call expression being traversed.
   * @return true to continue traversal.
   */
  bool TraverseCallExpr(clang::CallExpr *E);

  /**
   * @brief Marks an empty or all-no-op compound statement as a no-op.
   * @param S The compound statement being visited.
   * @return true to continue traversal.
   */
  bool VisitCompoundStmt(clang::CompoundStmt *S);

  /**
   * @brief Prunes an if statement whose branches are all no-ops and condition is side-effect-free.
   * See pruneIfNoOp.
   * @param S The if statement being visited.
   * @return true to continue traversal.
   */
  bool VisitIfStmt(clang::IfStmt *S);

  /**
   * @brief Prunes a while loop whose body is a no-op and condition side-effect-free.
   * @param S The while statement being visited.
   * @return true to continue traversal.
   */
  bool VisitWhileStmt(clang::WhileStmt *S);

  /**
   * @brief Same rule as VisitWhileStmt, for do/while loops.
   * @param S The do statement being visited.
   * @return true to continue traversal.
   */
  bool VisitDoStmt(clang::DoStmt *S);

  /**
   * @brief Same rule as VisitWhileStmt, for for loops.
   *
   * Init and increment clauses must also be side-effect-free; mutations of
   * the loop's own init-declared variables don't count, since they can't be
   * observed after the loop.
   *
   * @param S The for statement being visited.
   * @return true to continue traversal.
   */
  bool VisitForStmt(clang::ForStmt *S);

  /** @brief Post-order traversal so a statement's children are classified before it is. @return
   * true. */
  bool shouldTraversePostOrder();

  /**
   * @brief True if S contributes nothing once havocking is applied.
   *
   * Derived structurally from S (see computeNoOp). An expression statement
   * qualifies only if it is side-effect-free *and* contains a call this
   * transform havocs.
   *
   * @param S The statement to classify, or nullptr.
   */
  bool isNoOp(const clang::Stmt *S) const;

  /// Functions containing a call this visitor could not havoc (aggregate
  /// return, or a non-viable pointer return) — never safe to keep.
  const std::set<const clang::FunctionDecl *> &tainted() const { return _Tainted; }

  /// Helpers for havocked pointer calls, in traversal order; the consumer places them.
  const std::vector<HavocHelper> &helpers() const { return _Helpers; }

private:
  /**
   * @brief Erases a statement's text, at most once per statement.
   * @param S The statement to remove from the output buffer.
   */
  void eraseStmt(const clang::Stmt *S);

  /**
   * @brief Drops a void call spelled in macro text: erased with its trailing `;` when it is a
   * whole statement, otherwise replaced by `((void)0)`. Shared text is edited once.
   * @param E    The void call.
   * @param text Its main-file spelling, from rewritableSpelling.
   */
  void dropMacroSpelledCall(const clang::CallExpr *E, clang::CharSourceRange text);

  /**
   * @brief True if E can be deleted without changing observable behaviour.
   *
   * Havocked calls count as pure; calls left alone (system calls, aggregate
   * returns, non-viable pointer plans) do not.
   *
   * @param E           Expression to check, or nullptr (vacuously true).
   * @param mutableVars Variables whose mutation is unobservable, typically a
   *                    for-loop's own init-declared variables; empty elsewhere.
   */
  bool isSideEffectFree(const clang::Expr *E,
                        const std::set<const clang::VarDecl *> &mutableVars) const;

  /**
   * @brief isSideEffectFree for a for-loop's init clause, which may be a
   *        declaration rather than an expression.
   * @param init        The init clause, or nullptr.
   * @param mutableVars As in isSideEffectFree.
   */
  bool isInitSideEffectFree(const clang::Stmt *init,
                            const std::set<const clang::VarDecl *> &mutableVars) const;

  /**
   * @brief True if any call within S is one this transform havocs.
   * @param S Subtree to search, or nullptr.
   */
  bool containsHavocedCall(const clang::Stmt *S) const;

  /**
   * @brief Shared prune rule for if/while/do/for: erases S if it is a no-op.
   * @param S      The statement to erase if isNoOp accepts it.
   * @param keyLoc Leading keyword location, used only for debug logging.
   */
  void pruneIfNoOp(clang::Stmt *S, clang::SourceLocation keyLoc);

  /**
   * @brief Replaces a pointer-returning call with a call to a new helper that fills and returns
   *        storage on every call: @c malloc'd when the function frees the result (see
   *        resultIsFreed), else static. A call whose value is discarded is dropped like a void
   *        call.
   *
   * @param E     The pointer-returning call.
   * @param plan  Its viable pointer plan.
   * @param text  The call's rewritable spelling.
   * @param where Preformatted "file:line" for debug logging.
   * @return true to continue traversal.
   */
  bool havocPointerReturn(clang::CallExpr *E, const PointerPlan &plan, clang::CharSourceRange text,
                          const std::string &where);

  /**
   * @brief True if E's value is passed straight to a library free, or the lvalue that stores it
   *        is in its enclosing function's freedLvalues.
   */
  bool resultIsFreed(const clang::CallExpr *E) const;

  /**
   * @brief Lvalues whose value can reach a library @c free or @c realloc in @p func: each freed
   *        argument, and every lvalue whose value is copied into one, transitively.
   * Flow-insensitive; memoized.
   */
  const std::vector<StoreTarget> &freedLvalues(const clang::FunctionDecl *func) const;

  /// True if @p E is a whole statement of a compound statement, so its value is unused.
  bool isDiscarded(const clang::CallExpr *E) const;

  /**
   * @brief The FunctionDecl containing E.
   * @param E The call to locate.
   * @return The enclosing function, or nullptr (should not happen: every call
   *         site is inside some function body).
   */
  const clang::FunctionDecl *enclosingFunction(const clang::CallExpr *E) const;

  /**
   * @brief Computes statement-level vacuity structurally; isNoOp memoizes it.
   * @param S The statement to classify; never null.
   */
  bool computeNoOp(const clang::Stmt *S) const;

  /** @brief classifyCall's verdict for @p E, computed once per call. */
  const std::optional<HavocAction> &classify(const clang::CallExpr *E) const;

  clang::ASTContext *_C;
  std::shared_ptr<std::set<std::string>> _NeededFwdDecls;
  clang::Rewriter &_Rewriter;
  HavocBounds _Havoc;
  /** Memoized computeNoOp results; mutable so the const isNoOp can fill it. */
  mutable std::map<const clang::Stmt *, bool> _NoOpMemo;
  mutable std::map<const clang::CallExpr *, std::optional<HavocAction>> _Classified;
  /** Memoized freedLvalues results, per function. */
  mutable std::map<const clang::FunctionDecl *, std::vector<StoreTarget>> _FreedLvalues;
  /** Statements already removed from the buffer, so eraseStmt stays idempotent. */
  std::set<const clang::Stmt *> _ErasedStmts;
  /** Functions with an unhavockable call, per Mode::Reject. */
  std::set<const clang::FunctionDecl *> _Tainted;
  /** Numbers every pointer-return helper across the TU, keeping them unique. */
  unsigned _StubCounter = 0;
  std::vector<HavocHelper> _Helpers;
  /** File offsets of call text already replaced, so text spelled once but expanded often is
   * rewritten once. */
  std::set<unsigned> _RewrittenSpellings;
};
