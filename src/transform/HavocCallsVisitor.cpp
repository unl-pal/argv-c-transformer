// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "include/HavocCallsVisitor.hpp"

#include "DebugLog.hpp"
#include "HavocPolicy.hpp"
#include "VerifierNames.hpp"

#include <clang/AST/ASTTypeTraits.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/Expr.h>
#include <clang/AST/OperationKinds.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace {

struct HavocAction {
  enum class Mode { Erase, Inline, Pointer, Reject } mode;
  std::string replacement;     // Inline only.
  PointerPlan plan;            // Pointer only.
  clang::CharSourceRange text; // Inline, and Erase inside a macro: the file text to replace.
};

// True if E's value is an operand of an enclosing expression (`c ? f() : 0`, `(f(), 1)`), where
// erasing its text would leave the expression malformed.
bool feedsExpression(const clang::Expr *E, clang::ASTContext &C) {
  clang::DynTypedNode node = clang::DynTypedNode::create(*E);
  while (true) {
    clang::DynTypedNodeList parents = C.getParents(node);
    if (parents.empty()) return false;
    const auto *parent = parents[0].get<clang::Expr>();
    if (!parent) return false;
    if (!clang::isa<clang::ParenExpr, clang::ImplicitCastExpr>(parent)) return true;
    node = parents[0];
  }
}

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
std::optional<clang::CharSourceRange> rewritableSpelling(const clang::CallExpr *E,
                                                         clang::ASTContext &C) {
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
  if (range.isInvalid() || !mgr.isInMainFile(range.getBegin())) return std::nullopt;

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

// Decides whether a call is havocked, and into what. nullopt leaves a genuine
// library/verifier call alone; Mode::Reject also leaves the call's text alone
// but marks it unhavockable, so the caller taints the enclosing function
// rather than emitting a real call into an unsound benchmark. Stateless, so
// callable repeatedly for the same call.
std::optional<HavocAction> classifyCall(const clang::CallExpr *E, clang::ASTContext &C,
                                        const HavocBounds &havoc) {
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
    PointerPlan plan =
        planPointer(returnType, mgr, havoc); // storage/placement are the caller's job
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
  std::optional<clang::CharSourceRange> spelling = rewritableSpelling(E, C);
  if (!spelling) return HavocAction{HavocAction::Mode::Reject, "", {}, {}};
  action.text = *spelling;
  return action;
}

std::set<const clang::VarDecl *> loopLocalVars(const clang::Stmt *init) {
  std::set<const clang::VarDecl *> vars;
  if (const auto *declStmt = clang::dyn_cast_or_null<clang::DeclStmt>(init)) {
    for (const clang::Decl *D : declStmt->decls()) {
      if (const auto *VD = clang::dyn_cast<clang::VarDecl>(D)) vars.insert(VD);
    }
  }
  return vars;
}

const clang::VarDecl *referencedVar(const clang::Expr *E) {
  if (!E) return nullptr;
  if (const auto *DRE = clang::dyn_cast<clang::DeclRefExpr>(E->IgnoreParenCasts()))
    return clang::dyn_cast<clang::VarDecl>(DRE->getDecl());
  return nullptr;
}

// Consumes a `;` immediately following `S`, if there is one - left behind by
// erasing a dropped call or a pruned if/while/do/for with no trailing `;` of its own.
void eatTrailingSemicolon(clang::ASTContext *C, clang::Rewriter &rewriter, const clang::Stmt *S) {
  std::optional<clang::Token> next =
      clang::Lexer::findNextToken(S->getEndLoc(), C->getSourceManager(), C->getLangOpts());
  if (next && next->is(clang::tok::semi))
    rewriter.RemoveText(next->getLocation(), next->getLength());
}

// used to identify the thing being freed
std::optional<StoreTarget> lvalueTarget(const clang::Expr *E) {
  if (!E) return std::nullopt;
  E = E->IgnoreParenCasts();
  std::vector<const clang::FieldDecl *> fields;
  while (true) {
    if (const auto *member = clang::dyn_cast<clang::MemberExpr>(E)) {
      const auto *field = clang::dyn_cast<clang::FieldDecl>(member->getMemberDecl());
      if (!field) return std::nullopt;
      fields.insert(fields.begin(), field);
      E = member->getBase()->IgnoreParenCasts();
    } else if (const auto *subscript = clang::dyn_cast<clang::ArraySubscriptExpr>(E)) {
      fields.insert(fields.begin(), nullptr);
      E = subscript->getBase()->IgnoreParenCasts();
    } else if (const auto *deref = clang::dyn_cast<clang::UnaryOperator>(E);
               deref && deref->getOpcode() == clang::UO_Deref) {
      fields.insert(fields.begin(), nullptr);
      E = deref->getSubExpr()->IgnoreParenCasts();
    } else {
      break;
    }
  }
  const auto *ref = clang::dyn_cast<clang::DeclRefExpr>(E);
  const auto *var = ref ? clang::dyn_cast<clang::VarDecl>(ref->getDecl()) : nullptr;
  if (!var) return std::nullopt;
  return StoreTarget{var->getCanonicalDecl(), std::move(fields)};
}

bool namesFree(const clang::CallExpr *call) {
  const clang::FunctionDecl *callee = call->getDirectCallee();
  return callee && callee->getIdentifier() && call->getNumArgs() > 0 &&
         (callee->getName() == "free" || callee->getName() == "realloc");
}

/** What consumes a call's value, looking through parens, casts and conditional arms. */
struct ValueUse {
  clang::DynTypedNode user;
  const clang::Expr *operand; // the child of `user` carrying the value
};

std::optional<ValueUse> valueUse(const clang::CallExpr *E, clang::ASTContext &C) {
  clang::DynTypedNode node = clang::DynTypedNode::create(*E);
  while (true) {
    clang::DynTypedNodeList parents = C.getParents(node);
    if (parents.empty()) return std::nullopt;
    const auto *parent = parents[0].get<clang::Expr>();
    const auto *cond = parent ? clang::dyn_cast<clang::ConditionalOperator>(parent) : nullptr;
    bool transparent =
        parent &&
        (cond ? cond->getCond() != node.get<clang::Expr>()
              : clang::isa<clang::ParenExpr, clang::ImplicitCastExpr, clang::CStyleCastExpr>(
                    parent));
    if (!transparent) return ValueUse{parents[0], node.get<clang::Expr>()};
    node = parents[0];
  }
}

// Where a call's value is stored: the variable it initializes or the lvalue it is assigned to
std::optional<StoreTarget> storeTarget(const ValueUse &use) {
  if (const auto *var = use.user.get<clang::VarDecl>())
    return StoreTarget{var->getCanonicalDecl(), {}};
  const auto *assign = use.user.get<clang::BinaryOperator>();
  if (!assign || assign->getOpcode() != clang::BO_Assign || assign->getRHS() != use.operand)
    return std::nullopt;
  return lvalueTarget(assign->getLHS());
}

std::string locString(clang::SourceManager &mgr, clang::SourceLocation loc) {
  clang::PresumedLoc presumed = mgr.getPresumedLoc(loc);
  if (!presumed.isValid()) return "<unknown>";
  return std::string(presumed.getFilename()) + ":" + std::to_string(presumed.getLine());
}

/** @brief True if `S`'s text has a line that is a preprocessor directive. */
bool spansDirective(const clang::Stmt *S, const clang::ASTContext &context) {
  llvm::StringRef text =
      clang::Lexer::getSourceText(clang::CharSourceRange::getTokenRange(S->getSourceRange()),
                                  context.getSourceManager(), context.getLangOpts());
  for (size_t nl = text.find('\n'); nl != llvm::StringRef::npos; nl = text.find('\n', nl + 1))
    if (text.drop_front(nl + 1).ltrim(" \t").starts_with("#")) return true;
  return false;
}

} // namespace

// Anything not explicitly recognized is treated as side-effecting.
// `mutableVars`: a for-loop's own init-declared variables.
bool HavocCallsVisitor::isSideEffectFree(
    const clang::Expr *E, const std::set<const clang::VarDecl *> &mutableVars) const {
  if (!E) return true;
  E = E->IgnoreParenCasts();
  switch (E->getStmtClass()) {
  case clang::Stmt::DeclRefExprClass:
  case clang::Stmt::IntegerLiteralClass:
  case clang::Stmt::FloatingLiteralClass:
  case clang::Stmt::CharacterLiteralClass:
  case clang::Stmt::StringLiteralClass:
  case clang::Stmt::GNUNullExprClass:
  case clang::Stmt::UnaryExprOrTypeTraitExprClass: // sizeof / alignof
    return true;
  case clang::Stmt::CallExprClass: {
    const auto *CE = clang::cast<clang::CallExpr>(E);
    std::optional<HavocAction> action = classifyCall(CE, *_C, _Havoc);
    if (!action || action->mode == HavocAction::Mode::Reject)
      return false; // a rejected call is a real, unreplaced call: not pure
    return true;
  }
  case clang::Stmt::UnaryOperatorClass: {
    const auto *UO = clang::cast<clang::UnaryOperator>(E);
    if (UO->isIncrementDecrementOp())
      return mutableVars.count(referencedVar(UO->getSubExpr())) != 0;
    return isSideEffectFree(UO->getSubExpr(), mutableVars);
  }
  case clang::Stmt::BinaryOperatorClass: {
    const auto *BO = clang::cast<clang::BinaryOperator>(E);
    if (BO->isAssignmentOp())
      return mutableVars.count(referencedVar(BO->getLHS())) != 0 &&
             isSideEffectFree(BO->getRHS(), mutableVars);
    return isSideEffectFree(BO->getLHS(), mutableVars) &&
           isSideEffectFree(BO->getRHS(), mutableVars);
  }
  case clang::Stmt::ConditionalOperatorClass: {
    const auto *CO = clang::cast<clang::ConditionalOperator>(E);
    return isSideEffectFree(CO->getCond(), mutableVars) &&
           isSideEffectFree(CO->getTrueExpr(), mutableVars) &&
           isSideEffectFree(CO->getFalseExpr(), mutableVars);
  }
  case clang::Stmt::MemberExprClass:
    return isSideEffectFree(clang::cast<clang::MemberExpr>(E)->getBase(), mutableVars);
  case clang::Stmt::ArraySubscriptExprClass: {
    const auto *AS = clang::cast<clang::ArraySubscriptExpr>(E);
    return isSideEffectFree(AS->getBase(), mutableVars) &&
           isSideEffectFree(AS->getIdx(), mutableVars);
  }
  default:
    return false;
  }
}

bool HavocCallsVisitor::containsHavocedCall(const clang::Stmt *S) const {
  if (!S) return false;
  if (const auto *CE = clang::dyn_cast<clang::CallExpr>(S)) {
    std::optional<HavocAction> action = classifyCall(CE, *_C, _Havoc);
    if (action && action->mode != HavocAction::Mode::Reject) return true;
  }
  for (const clang::Stmt *child : S->children()) {
    if (containsHavocedCall(child)) return true;
  }
  return false;
}

// init is a declaration or a bare expression-statement, or null if omitted.
bool HavocCallsVisitor::isInitSideEffectFree(
    const clang::Stmt *init, const std::set<const clang::VarDecl *> &mutableVars) const {
  for (const clang::VarDecl *varDecl : mutableVars) {
    if (!isSideEffectFree(varDecl->getInit(), mutableVars)) return false;
  }
  if (const auto *E = clang::dyn_cast_or_null<clang::Expr>(init))
    return isSideEffectFree(E, mutableVars);
  return true;
}

HavocCallsVisitor::HavocCallsVisitor(clang::ASTContext *C,
                                     std::shared_ptr<std::set<std::string>> neededFwdDecls,
                                     clang::Rewriter &rewriter, HavocBounds havoc)
    : _C(C), _NeededFwdDecls(neededFwdDecls), _Rewriter(rewriter), _Havoc(havoc) {}

bool HavocCallsVisitor::TraverseCallExpr(clang::CallExpr *E) {
  std::optional<HavocAction> action = classifyCall(E, *_C, _Havoc);
  if (action && action->mode != HavocAction::Mode::Reject)
    return VisitCallExpr(E); // rewrites E outright; its arguments' text goes with it
  return RecursiveASTVisitor<HavocCallsVisitor>::TraverseCallExpr(E);
}

bool HavocCallsVisitor::VisitCallExpr(clang::CallExpr *E) {
  std::optional<HavocAction> action = classifyCall(E, *_C, _Havoc);
  if (!action) return true;

  std::string where = locString(_C->getSourceManager(), E->getExprLoc());
  if (action->mode == HavocAction::Mode::Reject) {
    if (const clang::FunctionDecl *enclosing = enclosingFunction(E)) {
      debugLog(2, "[transform] " + where + ": unhavockable call taints " +
                      enclosing->getNameAsString());
      _Tainted.insert(enclosing);
    }
    return true;
  }
  if (action->mode == HavocAction::Mode::Erase) {
    debugLog(4, "[transform] " + where + ": dropped void call");
    if (E->getBeginLoc().isMacroID() || E->getEndLoc().isMacroID())
      dropMacroSpelledCall(E, action->text);
    else if (feedsExpression(E, *_C))
      _Rewriter.ReplaceText(E->getSourceRange(), "((void)0)");
    else
      eraseStmt(E);
    return true;
  }
  if (action->mode == HavocAction::Mode::Pointer)
    return havocPointerReturn(E, action->plan, action->text, where);

  clang::SourceManager &mgr = _C->getSourceManager();
  if (!_RewrittenSpellings.insert(mgr.getFileOffset(action->text.getBegin())).second)
    return true; // text shared by several expansions (a #define body, a twice-used macro arg)
  debugLog(4, "[transform] " + where + ": havocked call -> " + action->replacement);
  _Rewriter.ReplaceText(action->text, action->replacement);
  return true;
}

// Walks parents to the CallExpr's nearest enclosing FunctionDecl; every call
// site is inside exactly one (file-scope initializers can't contain calls).
const clang::FunctionDecl *HavocCallsVisitor::enclosingFunction(const clang::CallExpr *E) const {
  clang::DynTypedNode node = clang::DynTypedNode::create(*E);
  while (true) {
    clang::DynTypedNodeList parents = _C->getParents(node);
    if (parents.empty()) return nullptr;
    const clang::DynTypedNode &parent = parents[0];
    if (const auto *func = parent.get<clang::FunctionDecl>()) return func;
    node = parent;
  }
}

bool HavocCallsVisitor::resultIsFreed(const clang::CallExpr *E) const {
  std::optional<ValueUse> use = valueUse(E, *_C);
  if (!use) return false;
  if (const auto *call = use->user.get<clang::CallExpr>()) // free(f())
    return namesFree(call) && call->getArg(0) == use->operand && !classifyCall(call, *_C, _Havoc);
  std::optional<StoreTarget> target = storeTarget(*use);
  const clang::FunctionDecl *func = enclosingFunction(E);
  if (!target || !func || !func->getBody()) return false;
  const std::vector<StoreTarget> &freed = freedLvalues(func);
  return std::find(freed.begin(), freed.end(), *target) != freed.end();
}

const std::vector<StoreTarget> &
HavocCallsVisitor::freedLvalues(const clang::FunctionDecl *func) const {
  auto [it, inserted] = _FreedLvalues.try_emplace(func);
  std::vector<StoreTarget> &freed = it->second;
  if (!inserted) return freed;

  std::vector<std::pair<StoreTarget, StoreTarget>> copies; // lhs = rhs, both lvalues
  auto addCopy = [&](StoreTarget lhs, const clang::Expr *rhs) {
    if (std::optional<StoreTarget> source = lvalueTarget(rhs))
      copies.emplace_back(std::move(lhs), std::move(*source));
  };
  std::vector<const clang::Stmt *> work{func->getBody()};
  while (!work.empty()) {
    const clang::Stmt *S = work.back();
    work.pop_back();
    if (!S) continue;
    if (const auto *call = clang::dyn_cast<clang::CallExpr>(S)) {
      std::optional<HavocAction> action = classifyCall(call, *_C, _Havoc);
      if (action && action->mode != HavocAction::Mode::Reject)
        continue; // replaced outright, arguments included
      if (!action && namesFree(call))
        if (std::optional<StoreTarget> arg = lvalueTarget(call->getArg(0)))
          freed.push_back(std::move(*arg));
    } else if (const auto *assign = clang::dyn_cast<clang::BinaryOperator>(S)) {
      if (assign->getOpcode() == clang::BO_Assign)
        if (std::optional<StoreTarget> lhs = lvalueTarget(assign->getLHS()))
          addCopy(std::move(*lhs), assign->getRHS());
    } else if (const auto *declStmt = clang::dyn_cast<clang::DeclStmt>(S)) {
      for (const clang::Decl *D : declStmt->decls())
        if (const auto *var = clang::dyn_cast<clang::VarDecl>(D))
          if (var->getInit()) addCopy(StoreTarget{var->getCanonicalDecl(), {}}, var->getInit());
    }
    for (const clang::Stmt *child : S->children())
      work.push_back(child);
  }

  auto isFreed = [&](const StoreTarget &t) {
    return std::find(freed.begin(), freed.end(), t) != freed.end();
  };
  for (bool grew = true; grew;) {
    grew = false;
    for (const auto &[lhs, rhs] : copies)
      if (isFreed(lhs) && !isFreed(rhs)) {
        freed.push_back(rhs);
        grew = true;
      }
  }
  return freed;
}

bool HavocCallsVisitor::isDiscarded(const clang::CallExpr *E) const {
  clang::DynTypedNode node = clang::DynTypedNode::create(*E);
  while (true) {
    clang::DynTypedNodeList parents = _C->getParents(node);
    if (parents.empty()) return false;
    if (parents[0].get<clang::CompoundStmt>()) {
      const auto *stmt = node.get<clang::Expr>();
      return stmt && stmt->IgnoreParenImpCasts() == E;
    }
    if (!parents[0].get<clang::ParenExpr>() && !parents[0].get<clang::ImplicitCastExpr>())
      return false;
    node = parents[0];
  }
}

bool HavocCallsVisitor::havocPointerReturn(clang::CallExpr *E, const PointerPlan &plan,
                                           clang::CharSourceRange text, const std::string &where) {
  bool inMacro = E->getBeginLoc().isMacroID() || E->getEndLoc().isMacroID();
  if (!inMacro && isDiscarded(E)) {
    debugLog(4, "[transform] " + where + ": dropped discarded pointer call");
    eraseStmt(E);
    return true;
  }
  const clang::FunctionDecl *func = enclosingFunction(E);
  if (!func) return true;
  clang::SourceManager &mgr = _C->getSourceManager();
  if (!_RewrittenSpellings.insert(mgr.getFileOffset(text.getBegin())).second)
    return true; // text shared by several expansions (a #define body, a twice-used macro arg)

  unsigned id = _StubCounter++;
  std::string helper = "__havoc_ret" + std::to_string(id);
  clang::QualType returnType = E->getCallReturnType(*_C);
  bool heap =
      resultIsFreed(E); // owned memory the code frees; anything else would be an invalid free
  PointerStorage store =
      renderPointerStorage(plan, "__hret" + std::to_string(id), returnType.getAsString(), "  ",
                           heap ? StorageKind::Heap : StorageKind::Static);
  std::string signature = helper + "(void)";
  returnType.getAsStringInternal(signature, _C->getPrintingPolicy());
  clang::CharSourceRange funcRange = mgr.getExpansionRange(func->getSourceRange());
  bool inFunction = !mgr.isBeforeInTranslationUnit(text.getBegin(), funcRange.getBegin()) &&
                    !mgr.isBeforeInTranslationUnit(funcRange.getEnd(), text.getBegin());
  _Helpers.push_back(
      {func, helper,
       "static " + signature + " {\n" + store.decls + "  return " + store.arg + ";\n}\n\n",
       inFunction});
  _Rewriter.ReplaceText(text, helper + "()");

  if (!plan.fwdDecl.empty()) _NeededFwdDecls->insert(plan.fwdDecl);
  debugLog(4, "[transform] " + where + ": havocked pointer call -> " + helper +
                  (heap ? " (heap: result freed)" : ""));
  return true;
}

void HavocCallsVisitor::dropMacroSpelledCall(const clang::CallExpr *E,
                                             clang::CharSourceRange text) {
  clang::SourceManager &mgr = _C->getSourceManager();
  if (!_RewrittenSpellings.insert(mgr.getFileOffset(text.getBegin())).second) return;
  bool discarded = isDiscarded(E);
  const char *after = mgr.getCharacterData(text.getEnd());
  unsigned skip = 0;
  while (after[skip] == ' ' || after[skip] == '\t')
    ++skip;
  // Without a `;` after it the text is part of an expression, e.g. a #define body `(u.f(n))`.
  if (!discarded || after[skip] != ';') {
    _Rewriter.ReplaceText(text, "((void)0)");
    return;
  }
  _Rewriter.RemoveText(text);
  _Rewriter.RemoveText(text.getEnd().getLocWithOffset(skip), 1);
}

// Idempotent: re-removing an already-erased range confuses the Rewriter's delta bookkeeping.
void HavocCallsVisitor::eraseStmt(const clang::Stmt *S) {
  if (!_ErasedStmts.insert(S).second) return;
  _Rewriter.ReplaceText(S->getSourceRange(), "");
}

bool HavocCallsVisitor::isNoOp(const clang::Stmt *S) const {
  if (!S || clang::isa<clang::NullStmt>(S)) return true;
  auto cached = _NoOpMemo.find(S);
  if (cached != _NoOpMemo.end()) return cached->second;
  return _NoOpMemo.emplace(S, computeNoOp(S))
      .first->second; // an enclosing statement re-asks about its children
}

bool HavocCallsVisitor::computeNoOp(const clang::Stmt *S) const {
  clang::SourceLocation begin = S->getBeginLoc();
  if (begin.isMacroID() || !_C->getSourceManager().isInMainFile(begin))
    return false; // unrewritable, so never vacuous
  // erasing it could take one half of an #if with it; braces keep a compound's balanced
  if (!clang::isa<clang::CompoundStmt>(S) && spansDirective(S, *_C)) return false;

  // pure AND contains our own rewrite - never an author's own dead code
  if (const auto *E = clang::dyn_cast<clang::Expr>(S))
    return containsHavocedCall(E) && isSideEffectFree(E, {});

  if (const auto *CS = clang::dyn_cast<clang::CompoundStmt>(S)) {
    for (const clang::Stmt *child : CS->body()) {
      if (!isNoOp(child)) return false;
    }
    return true;
  }

  if (!containsHavocedCall(S)) return false; // the author's own empty loop or branch stays

  if (const auto *ifS = clang::dyn_cast<clang::IfStmt>(S))
    return isNoOp(ifS->getThen()) && isNoOp(ifS->getElse()) && isSideEffectFree(ifS->getCond(), {});

  // pruning may turn a hang into termination - accepted, these are havoc artifacts
  if (const auto *whileS = clang::dyn_cast<clang::WhileStmt>(S))
    return isNoOp(whileS->getBody()) && isSideEffectFree(whileS->getCond(), {});

  if (const auto *doS = clang::dyn_cast<clang::DoStmt>(S))
    return isNoOp(doS->getBody()) && isSideEffectFree(doS->getCond(), {});

  if (const auto *forS = clang::dyn_cast<clang::ForStmt>(S)) {
    std::set<const clang::VarDecl *> mutableVars = loopLocalVars(forS->getInit());
    return isNoOp(forS->getBody()) && isSideEffectFree(forS->getCond(), mutableVars) &&
           isInitSideEffectFree(forS->getInit(), mutableVars) &&
           isSideEffectFree(forS->getInc(), mutableVars);
  }

  return false;
}

bool HavocCallsVisitor::VisitCompoundStmt(clang::CompoundStmt *S) {
  for (const clang::Stmt *child : S->body()) {
    if (!isNoOp(child)) continue;
    if (clang::isa<clang::NullStmt>(child) ||
        clang::isa<clang::CompoundStmt>(child)) // nothing further to erase
      continue;
    eraseStmt(child);
    eatTrailingSemicolon(_C, _Rewriter, child);
  }
  return true;
}

void HavocCallsVisitor::pruneIfNoOp(clang::Stmt *S, clang::SourceLocation keyLoc) {
  if (!isNoOp(S)) return;
  debugLog(3,
           "[transform] " + locString(_C->getSourceManager(), keyLoc) + ": pruned no-op statement");
  eraseStmt(S);
}

bool HavocCallsVisitor::VisitIfStmt(clang::IfStmt *S) {
  pruneIfNoOp(S, S->getIfLoc());
  return true;
}

bool HavocCallsVisitor::VisitWhileStmt(clang::WhileStmt *S) {
  pruneIfNoOp(S, S->getWhileLoc());
  return true;
}

bool HavocCallsVisitor::VisitDoStmt(clang::DoStmt *S) {
  pruneIfNoOp(S, S->getDoLoc());
  return true;
}

bool HavocCallsVisitor::VisitForStmt(clang::ForStmt *S) {
  pruneIfNoOp(S, S->getForLoc());
  return true;
}

bool HavocCallsVisitor::shouldTraversePostOrder() { return true; }
