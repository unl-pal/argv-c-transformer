// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "IndexUsage.hpp"
#include "ValueFlow.hpp"

#include <clang/AST/Expr.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/Builtins.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace {

/// The largest value an index reaches: integer param @c param + @c offset, or @c offset alone.
struct Term {
  std::optional<unsigned> param;
  int64_t offset = 0;
};

const clang::Expr *stripped(const clang::Expr *E) { return E ? E->IgnoreParenImpCasts() : nullptr; }

bool refersTo(const clang::Expr *E, const clang::ValueDecl *decl) {
  const auto *ref = llvm::dyn_cast_or_null<clang::DeclRefExpr>(stripped(E));
  return ref && ref->getDecl() == decl;
}

enum class Write { None, Lowers, Raises };

/// How @p parent writes @p use: taking its address counts as raising it.
Write writeOf(const clang::Stmt *use, const clang::Stmt *parent) {
  if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(parent)) {
    if (unary->isDecrementOp()) return Write::Lowers;
    return unary->isIncrementOp() || unary->getOpcode() == clang::UO_AddrOf ? Write::Raises
                                                                            : Write::None;
  }
  const auto *binary = llvm::dyn_cast_or_null<clang::BinaryOperator>(parent);
  if (!binary || !binary->isAssignmentOp() || binary->getLHS() != use) return Write::None;
  switch (binary->getOpcode()) {
  case clang::BO_SubAssign:
  case clang::BO_ShrAssign: // none of these exceed a non-negative n
  case clang::BO_AndAssign:
  case clang::BO_RemAssign:
    return Write::Lowers;
  default:
    return Write::Raises;
  }
}

class Analyzer : public clang::RecursiveASTVisitor<Analyzer> {
public:
  Analyzer(const clang::FunctionDecl *func, clang::ASTContext &C,
           const std::map<const clang::VarDecl *, int64_t> &fixed)
      : _C(C), _Fixed(fixed), _Body(func->getBody()), _PM(_Body), _HasLabel(containsLabel(_Body)) {
    std::vector<const clang::VarDecl *> pointers;
    for (unsigned i = 0; i < func->getNumParams(); ++i) {
      _Position[func->getParamDecl(i)] = i;
      if (func->getParamDecl(i)->getType()->isAnyPointerType())
        pointers.push_back(func->getParamDecl(i));
    }
    for (auto [alias, root] : exclusiveCopies(collectStores(_Body), pointers))
      _Aliases[alias] = _Position.at(llvm::cast<clang::ParmVarDecl>(root));
  }

  bool TraverseUnaryExprOrTypeTraitExpr(clang::UnaryExprOrTypeTraitExpr *,
                                        DataRecursionQueue * = nullptr) {
    return true; // unevaluated
  }

  bool VisitArraySubscriptExpr(clang::ArraySubscriptExpr *E) {
    access(E->getBase(), E->getIdx(), E);
    return true;
  }

  bool VisitUnaryOperator(clang::UnaryOperator *E) {
    if (E->getOpcode() != clang::UO_Deref) return true;
    const auto *sum = llvm::dyn_cast<clang::BinaryOperator>(stripped(E->getSubExpr()));
    if (!sum || sum->getOpcode() != clang::BO_Add) {
      access(E->getSubExpr(), nullptr, E);
      return true;
    }
    bool leftIsBase = sum->getLHS()->getType()->isAnyPointerType(); // *(p + i) or *(i + p)
    access(leftIsBase ? sum->getLHS() : sum->getRHS(), leftIsBase ? sum->getRHS() : sum->getLHS(),
           sum);
    return true;
  }

  bool VisitMemberExpr(clang::MemberExpr *E) {
    if (E->isArrow()) access(E->getBase(), nullptr, E);
    return true;
  }

  bool VisitCallExpr(clang::CallExpr *E) {
    const clang::FunctionDecl *callee = E->getDirectCallee();
    if (callee && isLibraryCallee(callee)) libraryCall(E, callee);
    return true;
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *E) {
    std::optional<unsigned> pos = intParam(E->getDecl());
    if (!pos) pos = pointerParam(E->getDecl());
    if (!pos) return true;
    auto [use, parent] = climb(E);
    if (writeOf(use, parent) != Write::Raises || isAliasCopy(parent)) return true;
    std::optional<int64_t> by = raisedBy(parent, E->getDecl());
    if (by && !inLoop(parent)) _Shift[*pos] += *by;
    else
      _Dropped.insert(*pos);
    return true;
  }

  /// Shifts every index into or by a param by the constants its raises add, summed: an access
  /// before a raise is over-constrained, never under. Drops a param raised any other way.
  IndexUsage finish() {
    for (auto [pos, by] : _Shift) {
      if (_Dropped.count(pos)) continue;
      if (auto from = usage.links.find(pos); from != usage.links.end())
        for (auto &[target, offset] : from->second)
          offset += by;
      for (auto &[integer, targets] : usage.links)
        for (auto &[target, offset] : targets)
          if (target.pointer == pos) offset += by;
      if (auto elems = usage.minElems.find(pos); elems != usage.minElems.end()) elems->second += by;
    }
    for (unsigned pos : _Dropped) {
      usage.links.erase(pos);
      usage.minElems.erase(pos);
      for (auto &[integer, targets] : usage.links)
        std::erase_if(targets, [&](const auto &link) { return link.first.pointer == pos; });
    }
    std::erase_if(usage.links, [](const auto &entry) { return entry.second.empty(); });
    return usage;
  }

  IndexUsage usage;

private:
  /// Records an access into @p base at @p index (null for element 0) at @p site.
  void access(const clang::Expr *base, const clang::Expr *index, const clang::Stmt *site) {
    std::optional<IndexTarget> target = resolve(base);
    if (!target) return;
    if (std::optional<Term> max = index ? upper(index, site) : Term{}) record(*target, *max);
  }

  /// Records an index reaching @p max into @p target: a link for its integer param, and the
  /// elements a pointer param must hold.
  void record(const IndexTarget &target, const Term &max) {
    if (max.param) {
      int64_t &largest = usage.links[*max.param].try_emplace(target, max.offset).first->second;
      largest = std::max(largest, max.offset);
    }
    if (!target.pointer || max.offset < 0) return;
    uint64_t &have = usage.minElems[*target.pointer];
    have = std::max(have, static_cast<uint64_t>(max.offset) + 1);
  }

  /// Bounds every buffer @p callee's prototype names by each @c size_t argument: an integer
  /// param length reaches index length - 1, and a constant byte length sizes a pointer param.
  void libraryCall(const clang::CallExpr *call, const clang::FunctionDecl *callee) {
    unsigned typed = std::min(call->getNumArgs(), callee->getNumParams());
    for (unsigned b = 0; b < typed; ++b) {
      const clang::Expr *buffer = call->getArg(b);
      std::optional<IndexTarget> target = resolve(buffer);
      if (!target || llvm::isa<clang::StringLiteral>(stripped(buffer)))
        continue; // string functions stop at a literal's terminator, not at a length
      for (unsigned k = 0; k < typed; ++k) {
        if (!_C.hasSameUnqualifiedType(callee->getParamDecl(k)->getType(), _C.getSizeType()))
          continue;
        if (isObjectSize(call->getArg(k))) continue; // a fortified call's capacity check
        std::optional<Term> length = upper(call->getArg(k), call);
        if (!length) continue;
        if (length->param) {
          record(*target, {length->param, length->offset - 1});
        } else if (target->pointer && length->offset > 0) {
          auto size = static_cast<int64_t>(elementBytes(stripped(buffer)->getType(), _C));
          record(*target, {std::nullopt, (length->offset + size - 1) / size - 1});
        }
      }
    }
  }

  /// What @p base indexes: a pointer param, a constant-size array (local, global or field), or
  /// neither.
  std::optional<IndexTarget> resolve(const clang::Expr *base) const {
    base = stripped(base);
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(base))
      if (std::optional<unsigned> pointer = pointerParam(ref->getDecl()))
        return IndexTarget{pointer};
    const clang::ConstantArrayType *array = _C.getAsConstantArrayType(base->getType());
    if (!array || array->getSize().isZero()) return std::nullopt;
    return IndexTarget{std::nullopt, array->getSize().getZExtValue()};
  }

  /// The non-negative constant a raise of @p decl adds: @c ++, @c += C, or @c = decl + C.
  std::optional<int64_t> raisedBy(const clang::Stmt *parent, const clang::ValueDecl *decl) const {
    if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(parent))
      return unary->isIncrementOp() ? std::optional<int64_t>(1) : std::nullopt;
    const auto *assign = llvm::cast<clang::BinaryOperator>(parent);
    const clang::Expr *added = nullptr;
    if (assign->getOpcode() == clang::BO_AddAssign) {
      added = assign->getRHS();
    } else if (const auto *sum = llvm::dyn_cast<clang::BinaryOperator>(stripped(assign->getRHS()));
               assign->getOpcode() == clang::BO_Assign && sum &&
               sum->getOpcode() == clang::BO_Add) {
      if (refersTo(sum->getLHS(), decl)) added = sum->getRHS();
      else if (refersTo(sum->getRHS(), decl))
        added = sum->getLHS();
    }
    std::optional<int64_t> by = added ? constant(added) : std::nullopt;
    return by && *by >= 0 ? by : std::nullopt;
  }

  /// True if @p S can run more than once: inside a loop, or in a body a label makes re-enterable.
  bool inLoop(const clang::Stmt *S) const {
    if (_HasLabel) return true;
    for (const clang::Stmt *up = _PM.getParent(S); up; up = _PM.getParent(up))
      if (llvm::isa<clang::ForStmt, clang::WhileStmt, clang::DoStmt>(up)) return true;
    return false;
  }

  static bool containsLabel(const clang::Stmt *S) {
    if (!S) return false;
    if (llvm::isa<clang::LabelStmt>(S)) return true;
    return std::any_of(S->child_begin(), S->child_end(), containsLabel);
  }

  static bool isObjectSize(const clang::Expr *E) {
    const auto *call = llvm::dyn_cast<clang::CallExpr>(stripped(E));
    unsigned id = call ? call->getBuiltinCallee() : 0;
    return id == clang::Builtin::BI__builtin_object_size ||
           id == clang::Builtin::BI__builtin_dynamic_object_size;
  }

  /// True if @p parent stores into an alias, which only ever copies its param.
  bool isAliasCopy(const clang::Stmt *parent) const {
    const auto *assign = llvm::dyn_cast_or_null<clang::BinaryOperator>(parent);
    if (!assign || assign->getOpcode() != clang::BO_Assign) return false;
    std::optional<StoreTarget> lhs = lvalueTarget(assign->getLHS());
    return lhs && lhs->fields.empty() && _Aliases.count(lhs->base);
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
    if (std::optional<int64_t> value = constant(E)) return Term{std::nullopt, *value};
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E)) {
      if (std::optional<unsigned> integer = intParam(ref->getDecl())) return Term{integer, 0};
      const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl());
      if (!var || !var->isLocalVarDecl()) return std::nullopt;
      if (std::optional<Term> max = inductionBound<true>(var, site)) return max;
      return assignedUpper(var);
    }
    if (const auto *choice = llvm::dyn_cast<clang::ConditionalOperator>(E)) // either arm may run
      return join(upper(choice->getTrueExpr(), site), upper(choice->getFalseExpr(), site));
    const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(E);
    if (!binary) return std::nullopt;
    switch (binary->getOpcode()) {
    case clang::BO_Add:
      return plus(upper(binary->getLHS(), site), upper(binary->getRHS(), site));
    case clang::BO_Sub: {
      std::optional<int64_t> least = lower(binary->getRHS(), site);
      if (!least) return std::nullopt;
      return plus(upper(binary->getLHS(), site), Term{std::nullopt, -*least});
    }
    case clang::BO_Rem: { // |x % y| < y for a positive y
      std::optional<Term> divisor = upper(binary->getRHS(), site);
      std::optional<int64_t> least = lower(binary->getRHS(), site);
      if (!divisor || divisor->param || !least || *least <= 0) return std::nullopt;
      return Term{std::nullopt, divisor->offset - 1};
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
        least = min && !min->param ? min->offset : assignedLower(var);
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
    } else if (const auto *choice = llvm::dyn_cast<clang::ConditionalOperator>(E)) {
      std::optional<int64_t> t = lower(choice->getTrueExpr(), site);
      std::optional<int64_t> f = lower(choice->getFalseExpr(), site);
      if (t && f) least = std::min(*t, *f);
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

    std::optional<int64_t> by = step(loop->getInc(), var);
    if (!by || writesOutsideStep(loop, var)) return std::nullopt;
    if ((*by > 0) != Upper) {
      if (Upper) return upper(start, loop);
      std::optional<int64_t> least = lower(start, loop);
      return least ? std::optional<Term>(Term{std::nullopt, *least}) : std::nullopt;
    }
    return conditionBound<Upper>(loop->getCond(), var, *by == 1 || *by == -1);
  }

  /// The constant @p inc moves @p var by: positive raises it, negative lowers it.
  std::optional<int64_t> step(const clang::Expr *inc, const clang::VarDecl *var) const {
    inc = stripped(inc);
    if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(inc)) {
      if (!unary->isIncrementDecrementOp() || !refersTo(unary->getSubExpr(), var))
        return std::nullopt;
      return unary->isIncrementOp() ? 1 : -1;
    }
    const auto *binary = llvm::dyn_cast_or_null<clang::CompoundAssignOperator>(inc);
    if (!binary || !refersTo(binary->getLHS(), var)) return std::nullopt;
    std::optional<int64_t> by = constant(binary->getRHS());
    if (!by || *by <= 0) return std::nullopt;
    if (binary->getOpcode() == clang::BO_AddAssign) return *by;
    if (binary->getOpcode() == clang::BO_SubAssign) return -*by;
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
        auto [use, parent] = self.climb(E);
        found = parent != inc && writeOf(use, parent) != Write::None;
        return !found;
      }
    } finder{{}, *this, var, stripped(loop->getInc())};
    finder.TraverseStmt(const_cast<clang::Stmt *>(loop->getBody()));
    if (loop->getCond()) finder.TraverseStmt(const_cast<clang::Expr *>(loop->getCond()));
    return finder.found;
  }

  /// The largest (@p Upper) or smallest value @p var takes while @p cond holds: the first @c &&
  /// conjunct comparing @c var against a bound with @c <, @c <= (@c >, @c >= for the smallest)
  /// or, when @p unitStep (a larger step can skip it), @c !=.
  template <bool Upper>
  std::optional<Term> conditionBound(const clang::Expr *cond, const clang::VarDecl *var,
                                     bool unitStep) const {
    const auto *binary = llvm::dyn_cast_or_null<clang::BinaryOperator>(stripped(cond));
    if (!binary) return std::nullopt;
    clang::BinaryOperatorKind op = binary->getOpcode();
    if (op == clang::BO_LAnd) {
      if (std::optional<Term> bound = conditionBound<Upper>(binary->getLHS(), var, unitStep))
        return bound;
      return conditionBound<Upper>(binary->getRHS(), var, unitStep);
    }
    const clang::Expr *limit = nullptr;
    if (refersTo(binary->getLHS(), var)) {
      limit = binary->getRHS();
    } else if (refersTo(binary->getRHS(), var)) {
      limit = binary->getLHS();
      op = clang::BinaryOperator::reverseComparisonOp(op);
    }
    if (!limit || (op == clang::BO_NE && !unitStep)) return std::nullopt;
    if (Upper) {
      if (op != clang::BO_LT && op != clang::BO_LE && op != clang::BO_NE) return std::nullopt;
      std::optional<Term> bound = upper(limit, binary);
      if (bound && op != clang::BO_LE) bound->offset -= 1;
      return bound;
    }
    if (op != clang::BO_GT && op != clang::BO_GE && op != clang::BO_NE) return std::nullopt;
    std::optional<int64_t> least = lower(limit, binary);
    if (!least) return std::nullopt;
    return Term{std::nullopt, op == clang::BO_GE ? *least : *least + 1};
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
        auto [use, parent] = self.climb(E);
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

  std::optional<unsigned> position(const clang::ValueDecl *decl) const {
    const auto *parm = llvm::dyn_cast_or_null<clang::ParmVarDecl>(decl);
    auto it = parm ? _Position.find(parm) : _Position.end();
    if (it == _Position.end()) return std::nullopt;
    return it->second;
  }

  /// @p decl's position if it is a pointer param, or the param's if it is an alias of one.
  std::optional<unsigned> pointerParam(const clang::ValueDecl *decl) const {
    if (auto alias = _Aliases.find(llvm::dyn_cast_or_null<clang::VarDecl>(decl));
        alias != _Aliases.end())
      return alias->second;
    std::optional<unsigned> pos = position(decl);
    return pos && decl->getType()->isAnyPointerType() ? pos : std::nullopt;
  }

  std::optional<unsigned> intParam(const clang::ValueDecl *decl) const {
    std::optional<unsigned> pos = position(decl);
    return pos && isIndexInteger(decl->getType()) ? pos : std::nullopt;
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

  /// @p use's parent past parens and implicit casts, and the outermost of those (the new use).
  std::pair<const clang::Stmt *, const clang::Stmt *> climb(const clang::Stmt *use) const {
    const clang::Stmt *parent = _PM.getParent(use);
    while (parent && llvm::isa<clang::ParenExpr, clang::ImplicitCastExpr>(parent)) {
      use = parent;
      parent = _PM.getParent(parent);
    }
    return {use, parent};
  }

  /// Breaks cycles through loop limits that name a loop variable (`i < i + 1`) and chains of
  /// locals defined from one another.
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
  std::map<const clang::ParmVarDecl *, unsigned> _Position;
  std::map<const clang::VarDecl *, unsigned>
      _Aliases; ///< Local -> position of the param it copies.
  bool _HasLabel;
  std::map<unsigned, int64_t> _Shift; ///< Param -> the constants its raises add, summed.
  std::set<unsigned> _Dropped;        ///< Params raised by anything but a constant, or in a loop.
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
