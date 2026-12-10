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

/** An lvalue naming a variable or a member chain within one (`v`, `s.a.b`, `s->buf`). */
struct StoreTarget {
  const clang::VarDecl *base;
  std::vector<const clang::FieldDecl *> fields; // member path from base to the lvalue
  bool operator==(const StoreTarget &) const = default;
};

/// Main-file offset ranges [begin, end) the havoc pass replaced or erased.
using EditedRanges = std::vector<std::pair<unsigned, unsigned>>;

/**
 * @brief Havocs every in-file function call so bodies become intraprocedural.
 *
 * Primitive returns -> {@code __VERIFIER_nondet_<type>()} inline; pointer
 * returns -> storage filled with {@code __VERIFIER_nondet_memory} (or,
 * for a C string, {@code __havoc_cstring_fill}), hoisted above the enclosing
 * statement (see {@code renderPointerStorage}); void and discarded pointer
 * returns dropped; aggregate returns left as-is. Dropped calls are marked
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
   * @param edited          Output; every range this pass replaces or erases.
   */
  HavocCallsVisitor(clang::ASTContext *C, std::shared_ptr<std::set<std::string>> neededFwdDecls,
                    clang::Rewriter &rewriter, HavocBounds havoc,
                    std::shared_ptr<EditedRanges> edited);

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

private:
  /**
   * @brief Erases a statement's text, at most once per statement.
   * @param S The statement to remove from the output buffer.
   */
  /// Records @p range in @c _Edited before it is replaced or erased.
  void noteEdit(clang::CharSourceRange range);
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
   * @brief Havocs a pointer-returning call by hoisting storage above the
   *        enclosing statement and substituting it for the call. The storage is
   *        heap memory when the function frees the result (see resultIsFreed),
   *        else stack.
   *
   * Storage (@ref renderPointerStorage) is emitted as statements before the
   * call's enclosing statement, and the call is replaced by a reference to it.
   * A call whose value is discarded is dropped like a void call; a call with
   * no block to hoist into (not inside a compound statement) is left as-is.
   *
   * @param E     The pointer-returning call.
   * @param plan  Its viable pointer plan.
   * @param where Preformatted "file:line" for debug logging.
   * @return true to continue traversal.
   */
  bool havocPointerReturn(clang::CallExpr *E, const PointerPlan &plan, const std::string &where);

  /**
   * @brief True if the variable or member that stores E's value is in its enclosing function's
   *        freedLvalues.
   */
  bool resultIsFreed(const clang::CallExpr *E) const;

  /**
   * @brief Lvalues whose value can reach a library @c free or @c realloc in @p func: each freed
   *        argument, and every lvalue whose value is copied into one, transitively.
   * Flow-insensitive; memoized.
   */
  const std::vector<StoreTarget> &freedLvalues(const clang::FunctionDecl *func) const;

  /**
   * @brief The statement a pointer call's storage must be hoisted above.
   *
   * Walks parents to the nearest node that is a direct child of a compound
   * statement. Sets @p discarded when the call is that statement's whole value
   * (a bare expression statement), meaning the value is unused.
   *
   * @param E         The call to locate.
   * @param discarded Out: true if the call's return value is unused.
   * @return The enclosing statement, or nullptr if the call is not inside a
   *         compound statement (no safe place to hoist).
   */
  const clang::Stmt *hoistAnchor(const clang::CallExpr *E, bool &discarded) const;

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

  clang::ASTContext *_C;
  std::shared_ptr<std::set<std::string>> _NeededFwdDecls;
  std::shared_ptr<EditedRanges> _Edited;
  clang::Rewriter &_Rewriter;
  HavocBounds _Havoc;
  /** Memoized computeNoOp results; mutable so the const isNoOp can fill it. */
  mutable std::map<const clang::Stmt *, bool> _NoOpMemo;
  /** Memoized freedLvalues results, per function. */
  mutable std::map<const clang::FunctionDecl *, std::vector<StoreTarget>> _FreedLvalues;
  /** Statements already removed from the buffer, so eraseStmt stays idempotent. */
  std::set<const clang::Stmt *> _ErasedStmts;
  /** Functions with an unhavockable call, per Mode::Reject. */
  std::set<const clang::FunctionDecl *> _Tainted;
  /** Names every hoisted pointer-return stub across the TU, keeping them unique. */
  unsigned _StubCounter = 0;
  /** File offsets of call text already replaced, so text spelled once but expanded often is
   * rewritten once. */
  std::set<unsigned> _RewrittenSpellings;
};
