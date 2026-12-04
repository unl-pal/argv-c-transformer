// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "IndexUsage.hpp"
#include "ValueFlow.hpp"

#include <clang/AST/Expr.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace {

/// The largest value an index reaches: @c param + @c offset, or @c offset alone when constant.
struct Term {
  const clang::ParmVarDecl *param = nullptr;
  int64_t offset = 0;
};

bool isIntParam(const clang::ParmVarDecl *parm) {
  clang::QualType type = parm->getType();
  return type->isIntegerType() && !type->isBooleanType() && !type->isEnumeralType();
}

const clang::Expr *stripped(const clang::Expr *E) { return E ? E->IgnoreParenImpCasts() : nullptr; }

bool refersTo(const clang::Expr *E, const clang::ValueDecl *decl) {
  const auto *ref = llvm::dyn_cast_or_null<clang::DeclRefExpr>(stripped(E));
  return ref && ref->getDecl() == decl;
}

class Analyzer : public clang::RecursiveASTVisitor<Analyzer> {
public:
  Analyzer(const clang::FunctionDecl *func, clang::ASTContext &C,
           const std::map<const clang::VarDecl *, int64_t> &fixed)
      : _C(C), _Fixed(fixed), _Body(func->getBody()), _PM(func->getBody()) {
    std::vector<const clang::VarDecl *> pointers;
    for (unsigned i = 0; i < func->getNumParams(); ++i) {
      _Params.push_back(func->getParamDecl(i));
      _Position[_Params.back()] = i;
      if (_Params.back()->getType()->isAnyPointerType()) {
        _Pointers[_Params.back()] = i;
        pointers.push_back(_Params.back());
      }
    }
    for (auto [alias, root] : exclusiveCopies(collectStores(_Body), pointers)) {
      _Aliases.insert(alias);
      _Pointers[alias] = _Pointers.at(root);
    }
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *E) {
    const auto *var = llvm::dyn_cast<clang::VarDecl>(E->getDecl());
    if (!var) return true;
    const clang::Stmt *use = E;
    const clang::Stmt *parent = climb(use);
    if (auto ptr = _Pointers.find(var->getCanonicalDecl()); ptr != _Pointers.end()) {
      if (!isAliasCopy(use, parent)) classifyPointerUse(ptr->second, use, parent);
      return true;
    }
    const auto *parm = llvm::dyn_cast<clang::ParmVarDecl>(var);
    auto pos = parm ? _Position.find(parm) : _Position.end();
    if (pos == _Position.end() || !isIntParam(parm)) return true;
    bool decrement = false;
    if (isModification(use, parent, decrement) && !decrement) _Raised.insert(parm);
    if (reachesPointerAccess(E)) usage.reaching.insert(pos->second);
    return true;
  }

  IndexUsage finish() {
    for (auto link = usage.links.begin(); link != usage.links.end();) {
      if (!_Raised.count(_Params[link->first])) {
        ++link;
        continue;
      }
      usage.conclusive = false; // its indices no longer bound it, but it still reaches them
      usage.reaching.insert(link->first);
      link = usage.links.erase(link);
    }
    return usage;
  }

  IndexUsage usage;

private:
  void classifyPointerUse(unsigned pointer, const clang::Stmt *use, const clang::Stmt *parent) {
    if (!parent || llvm::isa<clang::CompoundStmt>(parent) ||
        llvm::isa<clang::UnaryExprOrTypeTraitExpr>(parent))
      return;
    if (const auto *subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(parent)) {
      if (subscript->getBase() != use) return inconclusive(); // the pointer is the index
      return recordIndex(pointer, subscript->getIdx(), subscript);
    }
    if (const auto *member = llvm::dyn_cast<clang::MemberExpr>(parent)) {
      if (member->isArrow()) need(pointer, 1);
      return;
    }
    if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(parent)) {
      if (unary->getOpcode() == clang::UO_Deref) return need(pointer, 1);
      if (unary->getOpcode() == clang::UO_LNot) return;
      return inconclusive();
    }
    if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(parent)) {
      if (binary->isComparisonOp() || binary->isLogicalOp()) return;
      if (binary->getOpcode() == clang::BO_Sub &&
          stripped(binary->getRHS())->getType()->isAnyPointerType())
        return;                                   // pointer difference
      if (binary->getOpcode() == clang::BO_Add) { // *(p + i)
        const clang::Stmt *sum = binary;
        const auto *deref = llvm::dyn_cast_or_null<clang::UnaryOperator>(climb(sum));
        const clang::Expr *index = binary->getLHS() == use ? binary->getRHS() : binary->getLHS();
        if (deref && deref->getOpcode() == clang::UO_Deref)
          return recordIndex(pointer, index, binary);
      }
      return inconclusive();
    }
    if (const auto *cond = llvm::dyn_cast<clang::ConditionalOperator>(parent)) {
      if (cond->getCond() != use) inconclusive();
      return;
    }
    if (const auto *branch = llvm::dyn_cast<clang::IfStmt>(parent)) {
      if (branch->getCond() != use) inconclusive();
      return;
    }
    if (const auto *loop = llvm::dyn_cast<clang::WhileStmt>(parent)) {
      if (loop->getCond() != use) inconclusive();
      return;
    }
    if (const auto *loop = llvm::dyn_cast<clang::DoStmt>(parent)) {
      if (loop->getCond() != use) inconclusive();
      return;
    }
    if (const auto *loop = llvm::dyn_cast<clang::ForStmt>(parent)) {
      if (loop->getCond() != use) inconclusive();
      return;
    }
    if (const auto *cast = llvm::dyn_cast<clang::CStyleCastExpr>(parent)) {
      if (!cast->getType()->isVoidType()) inconclusive();
      return;
    }
    if (const auto *call = llvm::dyn_cast<clang::CallExpr>(parent)) {
      const clang::FunctionDecl *callee = call->getDirectCallee();
      if (!callee || call->getCallee() == use) return inconclusive();
      if (callee->getIdentifier() && callee->getName().starts_with("__VERIFIER_")) return;
      if (!isLibraryCallee(callee)) return; // an in-file call, havocked away
      return passedToExternal(pointer, call->arguments(), call);
    }
    if (const auto *recovery = llvm::dyn_cast<clang::RecoveryExpr>(parent))
      return passedToExternal(pointer, recovery->subExpressions(), recovery); // unresolved call
    inconclusive();
  }

  /// Records index @p index into @p pointer at @p site.
  void recordIndex(unsigned pointer, const clang::Expr *index, const clang::Stmt *site) {
    std::optional<Term> max = upper(index, site);
    if (!max) return inconclusive();
    if (max->param) usage.links[_Position.at(max->param)].insert({pointer, max->offset});
    else if (max->offset < 0)
      return inconclusive();
    if (max->offset >= 0) need(pointer, static_cast<uint64_t>(max->offset) + 1);
  }

  /// Records @p pointer passed to an external call with @p args; a length reaches index length - 1.
  template <typename Args>
  void passedToExternal(unsigned pointer, const Args &args, const clang::Stmt *site) {
    usage.passedToLibrary.insert(pointer);
    for (const clang::Expr *arg : args) {
      std::optional<Term> length = upper(arg, site);
      if (length && length->param)
        usage.links[_Position.at(length->param)].insert({pointer, length->offset - 1});
    }
  }

  /// True if @p use is the copy a store into an alias makes, or the alias written by one.
  bool isAliasCopy(const clang::Stmt *use, const clang::Stmt *parent) const {
    if (const auto *decl = llvm::dyn_cast_or_null<clang::DeclStmt>(parent))
      return std::any_of(decl->decl_begin(), decl->decl_end(), [&](const clang::Decl *D) {
        const auto *var = llvm::dyn_cast<clang::VarDecl>(D);
        return var && var->getInit() == use && _Aliases.count(var->getCanonicalDecl());
      });
    const auto *assign = llvm::dyn_cast_or_null<clang::BinaryOperator>(parent);
    if (!assign || assign->getOpcode() != clang::BO_Assign) return false;
    std::optional<StoreTarget> lhs = lvalueTarget(assign->getLHS());
    return lhs && lhs->fields.empty() && _Aliases.count(lhs->base) &&
           (assign->getRHS() == use || assign->getLHS() == use);
  }

  bool isLibraryCallee(const clang::FunctionDecl *callee) const {
    if (callee->isImplicit()) return callee->getBuiltinID() != 0;
    const clang::SourceManager &mgr = _C.getSourceManager();
    return !mgr.isInMainFile(callee->getLocation()) && mgr.isInSystemHeader(callee->getLocation());
  }

  /// The largest value @p E takes at @p site.
  std::optional<Term> upper(const clang::Expr *E, const clang::Stmt *site) const {
    E = stripped(E);
    if (!E || _Depth > kMaxDepth) return std::nullopt;
    DepthGuard guard(_Depth);
    if (std::optional<int64_t> value = constant(E)) return Term{nullptr, *value};
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E)) {
      if (const auto *parm = llvm::dyn_cast<clang::ParmVarDecl>(ref->getDecl()))
        return _Position.count(parm) && isIntParam(parm) ? std::optional<Term>(Term{parm, 0})
                                                         : std::nullopt;
      const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl());
      if (!var || !var->isLocalVarDecl()) return std::nullopt;
      if (std::optional<Term> max = inductionBound<true>(var, site)) return max;
      return assignedUpper(var);
    }
    const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(E);
    if (!binary) return std::nullopt;
    switch (binary->getOpcode()) {
    case clang::BO_Add:
      return plus(upper(binary->getLHS(), site), upper(binary->getRHS(), site));
    case clang::BO_Sub: {
      std::optional<int64_t> least = lower(binary->getRHS(), site);
      if (!least) return std::nullopt;
      return plus(upper(binary->getLHS(), site), Term{nullptr, -*least});
    }
    case clang::BO_Rem: { // |x % y| < y for a positive y
      std::optional<Term> divisor = upper(binary->getRHS(), site);
      std::optional<int64_t> least = lower(binary->getRHS(), site);
      if (!divisor || divisor->param || !least || *least <= 0) return std::nullopt;
      return Term{nullptr, divisor->offset - 1};
    }
    default:
      return std::nullopt;
    }
  }

  /// The smallest value @p E takes at @p site, when it is a constant.
  std::optional<int64_t> lower(const clang::Expr *E, const clang::Stmt *site) const {
    E = stripped(E);
    if (!E || _Depth > kMaxDepth) return std::nullopt;
    DepthGuard guard(_Depth);
    if (std::optional<int64_t> value = constant(E)) return value;
    std::optional<int64_t> least;
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E)) {
      const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl());
      if (var && var->isLocalVarDecl()) {
        std::optional<Term> min = inductionBound<false>(var, site);
        if (min && !min->param) least = min->offset;
        else
          least = assignedLower(var);
      }
    } else if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(E)) {
      if (binary->getOpcode() == clang::BO_Add) {
        std::optional<int64_t> l = lower(binary->getLHS(), site), r = lower(binary->getRHS(), site);
        if (l && r) least = *l + *r;
      } else if (binary->getOpcode() == clang::BO_Sub) {
        std::optional<int64_t> l = lower(binary->getLHS(), site);
        std::optional<Term> r = upper(binary->getRHS(), site);
        if (l && r && !r->param) least = *l - r->offset;
      }
    }
    if (!least && E->getType()->isUnsignedIntegerType()) least = 0;
    return least;
  }

  /// The largest (@p Upper) or smallest value loop variable @p var takes at @p site, from the
  /// innermost enclosing @c for loop that counts it.
  template <bool Upper>
  std::optional<Term> inductionBound(const clang::VarDecl *var, const clang::Stmt *site) const {
    for (const clang::Stmt *child = site, *parent = _PM.getParent(site); parent;
         child = parent, parent = _PM.getParent(parent)) {
      const auto *loop = llvm::dyn_cast<clang::ForStmt>(parent);
      if (!loop || child == loop->getInit()) continue;
      if (std::optional<Term> bound = loopBound<Upper>(loop, var)) return bound;
    }
    return std::nullopt;
  }

  /// The largest (@p Upper) or smallest value @p var takes inside @p loop, if @p loop counts it
  /// monotonically: the start on the side it moves away from, the condition on the other.
  template <bool Upper>
  std::optional<Term> loopBound(const clang::ForStmt *loop, const clang::VarDecl *var) const {
    const clang::Expr *start = nullptr;
    if (const auto *decl = llvm::dyn_cast_or_null<clang::DeclStmt>(loop->getInit())) {
      if (decl->isSingleDecl() && decl->getSingleDecl() == var) start = var->getInit();
    } else if (const auto *assign =
                   llvm::dyn_cast_or_null<clang::BinaryOperator>(loop->getInit())) {
      if (assign->getOpcode() == clang::BO_Assign && refersTo(assign->getLHS(), var))
        start = assign->getRHS();
    }
    if (!start) return std::nullopt;

    std::optional<bool> up = step(loop->getInc(), var);
    if (!up || writesOutsideStep(loop, var)) return std::nullopt;
    if (*up != Upper) {
      if (Upper) return upper(start, loop);
      std::optional<int64_t> least = lower(start, loop);
      return least ? std::optional<Term>(Term{nullptr, *least}) : std::nullopt;
    }

    std::optional<Term> limit;
    forEachConjunct(loop->getCond(), [&](const clang::Expr *conjunct) {
      if (!limit) limit = conditionBound<Upper>(conjunct, var);
    });
    return limit;
  }

  /// True for a step that raises @p var, false for one that lowers it, nullopt for anything else.
  std::optional<bool> step(const clang::Expr *inc, const clang::VarDecl *var) const {
    inc = stripped(inc);
    if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(inc)) {
      if (!unary->isIncrementDecrementOp() || !refersTo(unary->getSubExpr(), var))
        return std::nullopt;
      return unary->isIncrementOp();
    }
    const auto *binary = llvm::dyn_cast_or_null<clang::CompoundAssignOperator>(inc);
    if (!binary || !refersTo(binary->getLHS(), var)) return std::nullopt;
    std::optional<int64_t> by = constant(binary->getRHS());
    if (!by || *by <= 0) return std::nullopt;
    if (binary->getOpcode() == clang::BO_AddAssign) return true;
    if (binary->getOpcode() == clang::BO_SubAssign) return false;
    return std::nullopt;
  }

  /// True if @p var is written or has its address taken anywhere in @p loop but its step.
  bool writesOutsideStep(const clang::ForStmt *loop, const clang::VarDecl *var) const {
    struct Finder : clang::RecursiveASTVisitor<Finder> {
      const Analyzer &self;
      const clang::VarDecl *var;
      const clang::Stmt *inc;
      bool found = false;
      bool VisitDeclRefExpr(clang::DeclRefExpr *E) {
        if (E->getDecl() != var) return true;
        const clang::Stmt *use = E;
        const clang::Stmt *parent = self.climb(use);
        bool decrement = false;
        if (parent != inc && isModification(use, parent, decrement)) found = true;
        return !found;
      }
    } finder{{}, *this, var, loop->getInc() ? stripped(loop->getInc()) : nullptr};
    finder.TraverseStmt(const_cast<clang::Stmt *>(loop->getBody()));
    if (loop->getCond()) finder.TraverseStmt(const_cast<clang::Expr *>(loop->getCond()));
    return finder.found;
  }

  /// The largest (@p Upper) or smallest value @p var takes while @p cond holds: @c var compared
  /// against a bound with @c <, @c <=, @c != (or @c >, @c >=, @c != for the smallest), either
  /// side.
  template <bool Upper>
  std::optional<Term> conditionBound(const clang::Expr *cond, const clang::VarDecl *var) const {
    const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(cond);
    if (!binary) return std::nullopt;
    clang::BinaryOperatorKind op = binary->getOpcode();
    const clang::Expr *limit = nullptr;
    if (refersTo(binary->getLHS(), var)) {
      limit = binary->getRHS();
    } else if (refersTo(binary->getRHS(), var)) {
      limit = binary->getLHS();
      op = clang::BinaryOperator::reverseComparisonOp(op);
    }
    if (!limit) return std::nullopt;
    if (Upper) {
      std::optional<Term> bound = upper(limit, cond);
      if (!bound) return std::nullopt;
      if (op == clang::BO_LT || op == clang::BO_NE) bound->offset -= 1;
      else if (op != clang::BO_LE)
        return std::nullopt;
      return bound;
    }
    std::optional<int64_t> bound = lower(limit, cond);
    if (!bound) return std::nullopt;
    if (op == clang::BO_GT || op == clang::BO_NE) return Term{nullptr, *bound + 1};
    if (op == clang::BO_GE) return Term{nullptr, *bound};
    return std::nullopt;
  }

  template <typename Fn> static void forEachConjunct(const clang::Expr *E, Fn fn) {
    E = stripped(E);
    if (!E) return;
    if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(E);
        binary && binary->getOpcode() == clang::BO_LAnd) {
      forEachConjunct(binary->getLHS(), fn);
      forEachConjunct(binary->getRHS(), fn);
      return;
    }
    fn(E);
  }

  /// Every write to a local variable in the body.
  struct Writes {
    std::vector<const clang::Expr *> values; ///< Initializer and plain assignments.
    bool raised = false;                     ///< Incremented or added to.
    bool lowered = false;                    ///< Decremented or subtracted from.
    bool opaque = false;                     ///< Any other write, or its address taken.
  };

  const Writes &writesOf(const clang::VarDecl *var) const {
    auto cached = _Writes.find(var);
    if (cached != _Writes.end()) return cached->second;
    Writes &writes = _Writes[var];
    if (const clang::Expr *init = var->getInit()) writes.values.push_back(init);
    struct Finder : clang::RecursiveASTVisitor<Finder> {
      const Analyzer &self;
      const clang::VarDecl *var;
      Writes &writes;
      bool VisitDeclRefExpr(clang::DeclRefExpr *E) {
        if (E->getDecl() != var) return true;
        const clang::Stmt *use = E;
        const clang::Stmt *parent = self.climb(use);
        if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(parent)) {
          if (unary->isIncrementOp()) writes.raised = true;
          else if (unary->isDecrementOp())
            writes.lowered = true;
          else if (unary->getOpcode() == clang::UO_AddrOf)
            writes.opaque = true;
        } else if (const auto *binary = llvm::dyn_cast_or_null<clang::BinaryOperator>(parent);
                   binary && binary->isAssignmentOp() && binary->getLHS() == use) {
          std::optional<int64_t> by = self.constant(binary->getRHS());
          if (binary->getOpcode() == clang::BO_Assign) writes.values.push_back(binary->getRHS());
          else if (binary->getOpcode() == clang::BO_AddAssign && by && *by >= 0)
            writes.raised = true;
          else if (binary->getOpcode() == clang::BO_SubAssign && by && *by >= 0)
            writes.lowered = true;
          else
            writes.opaque = true;
        }
        return true;
      }
    } finder{{}, *this, var, writes};
    finder.TraverseStmt(_Body);
    return writes;
  }

  /// The largest value ever stored in @p var, each value bounded where it is stored.
  std::optional<Term> assignedUpper(const clang::VarDecl *var) const {
    if (!_Evaluating.insert(var).second) return std::nullopt; // defined in terms of itself
    const Writes &writes = writesOf(var);
    std::optional<Term> max;
    if (!writes.opaque && !writes.raised && !writes.values.empty()) {
      max = upper(writes.values.front(), writes.values.front());
      for (size_t i = 1; max && i < writes.values.size(); ++i)
        max = join(max, upper(writes.values[i], writes.values[i]));
    }
    _Evaluating.erase(var);
    return max;
  }

  /// The smallest value ever stored in @p var, when it is a constant.
  std::optional<int64_t> assignedLower(const clang::VarDecl *var) const {
    if (!_Evaluating.insert(var).second) return std::nullopt;
    const Writes &writes = writesOf(var);
    std::optional<int64_t> min;
    if (!writes.opaque && !writes.lowered && !writes.values.empty()) {
      min = lower(writes.values.front(), writes.values.front());
      for (size_t i = 1; min && i < writes.values.size(); ++i) {
        std::optional<int64_t> next = lower(writes.values[i], writes.values[i]);
        min = next ? std::optional<int64_t>(std::min(*min, *next)) : std::nullopt;
      }
    }
    _Evaluating.erase(var);
    return min;
  }

  /// True if @p use sits in an index, a pointer offset or an external call's arguments alongside a
  /// pointer param, or in the condition of a loop whose body uses one.
  bool reachesPointerAccess(const clang::Stmt *use) const {
    for (const clang::Stmt *child = use, *up = _PM.getParent(use); up;
         child = up, up = _PM.getParent(up)) {
      if (const auto *subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(up))
        return subscript->getIdx() == child && mentionsPointer(subscript->getBase());
      if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(up);
          binary && binary->isAdditiveOp() && binary->getType()->isAnyPointerType())
        return mentionsPointer(binary->getLHS() == child ? binary->getRHS() : binary->getLHS());
      if (const auto *call = llvm::dyn_cast<clang::CallExpr>(up)) {
        const clang::FunctionDecl *callee = call->getDirectCallee();
        if (callee && !isLibraryCallee(callee)) return false; // an in-file call, havocked away
      }
      if (llvm::isa<clang::CallExpr, clang::RecoveryExpr>(up))
        return std::any_of(up->child_begin(), up->child_end(), [&](const clang::Stmt *arg) {
          return arg != child && mentionsPointer(arg);
        });
      if (const auto *loop = llvm::dyn_cast<clang::WhileStmt>(up))
        return loop->getCond() == child && mentionsPointer(loop->getBody());
      if (const auto *loop = llvm::dyn_cast<clang::DoStmt>(up))
        return loop->getCond() == child && mentionsPointer(loop->getBody());
      if (const auto *loop = llvm::dyn_cast<clang::ForStmt>(up))
        return loop->getCond() == child && mentionsPointer(loop->getBody());
      if (!llvm::isa<clang::Expr>(up)) return false;
    }
    return false;
  }

  /// True if @p E names a pointer param or an alias of one anywhere inside it.
  bool mentionsPointer(const clang::Stmt *E) const {
    if (!E) return false;
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E))
      if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
        return _Pointers.count(var->getCanonicalDecl());
    return std::any_of(E->child_begin(), E->child_end(),
                       [&](const clang::Stmt *child) { return mentionsPointer(child); });
  }

  /// The value of @p E when constant, including file-scope integers nothing writes.
  std::optional<int64_t> constant(const clang::Expr *E) const {
    E = stripped(E);
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E))
      if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
        if (auto fixed = _Fixed.find(var->getCanonicalDecl()); fixed != _Fixed.end())
          return fixed->second;
    clang::Expr::EvalResult result;
    if (!E->EvaluateAsInt(result, _C)) return std::nullopt;
    const llvm::APSInt &value = result.Val.getInt();
    if (value.getSignificantBits() > 63) return std::nullopt;
    return value.getExtValue();
  }

  static std::optional<Term> plus(std::optional<Term> a, std::optional<Term> b) {
    if (!a || !b || (a->param && b->param)) return std::nullopt;
    return Term{a->param ? a->param : b->param, a->offset + b->offset};
  }

  /// The larger of two upper bounds, when they are comparable.
  static std::optional<Term> join(std::optional<Term> a, std::optional<Term> b) {
    if (!a || !b || a->param != b->param) return std::nullopt;
    return Term{a->param, std::max(a->offset, b->offset)};
  }

  /// Advances @p use past parens and implicit casts; returns its parent, or null at the root.
  const clang::Stmt *climb(const clang::Stmt *&use) const {
    const clang::Stmt *parent = _PM.getParent(use);
    while (parent &&
           (llvm::isa<clang::ParenExpr>(parent) || llvm::isa<clang::ImplicitCastExpr>(parent))) {
      use = parent;
      parent = _PM.getParent(parent);
    }
    return parent;
  }

  /// True if @p parent writes through or takes the address of @p use; @p decrement set when it
  /// only ever lowers the value.
  static bool isModification(const clang::Stmt *use, const clang::Stmt *parent, bool &decrement) {
    if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(parent)) {
      decrement = unary->isDecrementOp();
      return unary->isIncrementDecrementOp() || unary->getOpcode() == clang::UO_AddrOf;
    }
    if (const auto *binary = llvm::dyn_cast_or_null<clang::BinaryOperator>(parent)) {
      if (!binary->isAssignmentOp() || binary->getLHS() != use) return false;
      decrement = binary->getOpcode() == clang::BO_SubAssign;
      return true;
    }
    return false;
  }

  void inconclusive() { usage.conclusive = false; }

  void need(unsigned pointer, uint64_t elems) {
    uint64_t &have = usage.minElems[pointer];
    if (elems > have) have = elems;
  }

  /// Bounds recursion through chains of locals defined from one another.
  struct DepthGuard {
    unsigned &depth;
    explicit DepthGuard(unsigned &d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
  };
  static constexpr unsigned kMaxDepth = 64;

  clang::ASTContext &_C;
  const std::map<const clang::VarDecl *, int64_t> &_Fixed;
  clang::Stmt *_Body;
  clang::ParentMap _PM;
  mutable std::map<const clang::VarDecl *, Writes> _Writes;
  mutable std::set<const clang::VarDecl *> _Evaluating;
  mutable unsigned _Depth = 0;
  std::vector<const clang::ParmVarDecl *> _Params;
  std::map<const clang::ParmVarDecl *, unsigned> _Position;
  std::map<const clang::VarDecl *, unsigned> _Pointers; ///< Pointer params and their aliases.
  std::set<const clang::VarDecl *> _Aliases;
  std::set<const clang::ParmVarDecl *> _Raised; ///< Integer params increased or reassigned.
};

/// Collects file-scope integers with a constant initializer that nothing in the TU writes.
class FixedGlobals : public clang::RecursiveASTVisitor<FixedGlobals> {
public:
  explicit FixedGlobals(clang::ASTContext &C) : _C(C) {}

  bool VisitVarDecl(clang::VarDecl *var) {
    const clang::VarDecl *def = var->getCanonicalDecl();
    const clang::Expr *init = var->getAnyInitializer();
    if (!def->isFileVarDecl() || !def->getType()->isIntegerType() ||
        def->getType().isVolatileQualified() || !init)
      return true;
    clang::Expr::EvalResult result;
    if (init->EvaluateAsInt(result, _C) && result.Val.getInt().getSignificantBits() <= 63)
      _Initial[def] = result.Val.getInt().getExtValue();
    return true;
  }

  bool VisitUnaryOperator(clang::UnaryOperator *E) {
    if (E->isIncrementDecrementOp() || E->getOpcode() == clang::UO_AddrOf)
      markWritten(E->getSubExpr());
    return true;
  }

  bool VisitBinaryOperator(clang::BinaryOperator *E) {
    if (E->isAssignmentOp()) markWritten(E->getLHS());
    return true;
  }

  std::map<const clang::VarDecl *, int64_t> result() const {
    std::map<const clang::VarDecl *, int64_t> fixed;
    for (const auto &[var, value] : _Initial)
      if (!_Written.count(var)) fixed[var] = value;
    return fixed;
  }

private:
  void markWritten(const clang::Expr *E) {
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(stripped(E)))
      if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
        _Written.insert(var->getCanonicalDecl());
  }

  clang::ASTContext &_C;
  std::map<const clang::VarDecl *, int64_t> _Initial;
  std::set<const clang::VarDecl *> _Written;
};

} // namespace

IndexUsageAnalyzer::IndexUsageAnalyzer(clang::ASTContext &context) : _Context(context) {
  FixedGlobals globals(context);
  globals.TraverseDecl(context.getTranslationUnitDecl());
  _Fixed = globals.result();
}

IndexUsage IndexUsageAnalyzer::analyze(const clang::FunctionDecl *func) const {
  clang::Stmt *body = func->getBody();
  if (!body) return {};
  Analyzer analyzer(func, _Context, _Fixed);
  analyzer.TraverseStmt(body);
  return analyzer.finish();
}
