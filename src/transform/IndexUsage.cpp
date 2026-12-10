// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "IndexUsage.hpp"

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
  Analyzer(const clang::FunctionDecl *func, clang::ASTContext &C) : _C(C), _PM(func->getBody()) {
    for (unsigned i = 0; i < func->getNumParams(); ++i)
      _Position[func->getParamDecl(i)] = i;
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
    if (writeOf(use, parent) == Write::Raises) _Raised.insert(*pos);
    return true;
  }

  /// Drops the evidence of every raised param: an index into or by it no longer measures from the
  /// value @c main chose.
  IndexUsage finish() {
    for (unsigned pos : _Raised) {
      usage.links.erase(pos);
      usage.minElems.erase(pos);
      for (auto &[integer, targets] : usage.links)
        std::erase_if(targets, [&](const auto &link) { return link.first.pointer == pos; });
      std::erase_if(usage.accesses, [&](const LinkedAccess &access) {
        return access.param == pos || access.target.pointer == pos;
      });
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
    std::optional<Term> max = index ? upper(index, site) : Term{};
    if (!max) return;
    record(*target, *max);
    if (max->param)
      usage.accesses.push_back({index, site, *max->param, *target, max->offset, false});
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

  /// Bounds every buffer @p callee's prototype names by each integer param in a @c size_t
  /// argument: a length reaches index length - 1.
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
        std::optional<Term> length = upper(call->getArg(k), call);
        if (!length || !length->param) continue;
        record(*target, {length->param, length->offset - 1});
        usage.accesses.push_back(
            {call->getArg(k), call, *length->param, *target, length->offset - 1, true});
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
      return inductionBound(var, site);
    }
    const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(E);
    if (!binary) return std::nullopt;
    if (binary->getOpcode() == clang::BO_Add)
      return plus(upper(binary->getLHS(), site), upper(binary->getRHS(), site));
    if (binary->getOpcode() == clang::BO_Sub)
      if (std::optional<int64_t> by = constant(binary->getRHS()))
        return plus(upper(binary->getLHS(), site), Term{std::nullopt, -*by});
    return std::nullopt;
  }

  /// The largest value loop variable @p var takes at @p site, from the innermost enclosing @c for
  /// loop that counts it.
  std::optional<Term> inductionBound(const clang::VarDecl *var, const clang::Stmt *site) const {
    for (const clang::Stmt *child = site, *parent = _PM.getParent(site); parent;
         child = parent, parent = _PM.getParent(parent)) {
      const auto *loop = llvm::dyn_cast<clang::ForStmt>(parent);
      if (!loop || child == loop->getInit()) continue;
      if (std::optional<Term> bound = loopBound(loop, var)) return bound;
    }
    return std::nullopt;
  }

  /// The largest value @p var takes inside @p loop, if @p loop starts it and only ever raises it:
  /// the limit in its condition.
  std::optional<Term> loopBound(const clang::ForStmt *loop, const clang::VarDecl *var) const {
    bool starts = false;
    if (const auto *decl = llvm::dyn_cast_or_null<clang::DeclStmt>(loop->getInit()))
      starts = decl->isSingleDecl() && decl->getSingleDecl() == var;
    else if (const auto *assign = llvm::dyn_cast_or_null<clang::BinaryOperator>(loop->getInit()))
      starts = assign->getOpcode() == clang::BO_Assign && refersTo(assign->getLHS(), var);
    std::optional<int64_t> by = step(loop->getInc(), var);
    if (!starts || !by || writesOutsideStep(loop, var)) return std::nullopt;
    return conditionBound(loop->getCond(), var, *by == 1);
  }

  /// The positive constant @p inc raises @p var by, if it does.
  std::optional<int64_t> step(const clang::Expr *inc, const clang::VarDecl *var) const {
    inc = stripped(inc);
    if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(inc)) {
      if (!unary->isIncrementOp() || !refersTo(unary->getSubExpr(), var)) return std::nullopt;
      return 1;
    }
    const auto *binary = llvm::dyn_cast_or_null<clang::CompoundAssignOperator>(inc);
    if (!binary || binary->getOpcode() != clang::BO_AddAssign || !refersTo(binary->getLHS(), var))
      return std::nullopt;
    std::optional<int64_t> by = constant(binary->getRHS());
    return by && *by > 0 ? by : std::nullopt;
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

  /// The largest value @p var takes while @p cond holds: the first @c && conjunct comparing @c var
  /// against a bound with @c <, @c <= or, when @p unitStep (a larger step can skip it), @c !=.
  std::optional<Term> conditionBound(const clang::Expr *cond, const clang::VarDecl *var,
                                     bool unitStep) const {
    const auto *binary = llvm::dyn_cast_or_null<clang::BinaryOperator>(stripped(cond));
    if (!binary) return std::nullopt;
    clang::BinaryOperatorKind op = binary->getOpcode();
    if (op == clang::BO_LAnd) {
      if (std::optional<Term> bound = conditionBound(binary->getLHS(), var, unitStep)) return bound;
      return conditionBound(binary->getRHS(), var, unitStep);
    }
    const clang::Expr *limit = nullptr;
    if (refersTo(binary->getLHS(), var)) {
      limit = binary->getRHS();
    } else if (refersTo(binary->getRHS(), var)) {
      limit = binary->getLHS();
      op = clang::BinaryOperator::reverseComparisonOp(op);
    }
    if (!limit || (op != clang::BO_LT && op != clang::BO_LE && (op != clang::BO_NE || !unitStep)))
      return std::nullopt;
    std::optional<Term> bound = upper(limit, binary);
    if (bound && op != clang::BO_LE) bound->offset -= 1;
    return bound;
  }

  std::optional<unsigned> position(const clang::ValueDecl *decl) const {
    const auto *parm = llvm::dyn_cast_or_null<clang::ParmVarDecl>(decl);
    auto it = parm ? _Position.find(parm) : _Position.end();
    if (it == _Position.end()) return std::nullopt;
    return it->second;
  }

  std::optional<unsigned> pointerParam(const clang::ValueDecl *decl) const {
    std::optional<unsigned> pos = position(decl);
    return pos && decl->getType()->isAnyPointerType() ? pos : std::nullopt;
  }

  std::optional<unsigned> intParam(const clang::ValueDecl *decl) const {
    std::optional<unsigned> pos = position(decl);
    return pos && isIndexInteger(decl->getType()) ? pos : std::nullopt;
  }

  /// The value of @p E when it is a constant expression.
  std::optional<int64_t> constant(const clang::Expr *E) const {
    clang::Expr::EvalResult result;
    if (!stripped(E)->EvaluateAsInt(result, _C)) return std::nullopt;
    const llvm::APSInt &value = result.Val.getInt();
    if (value.getSignificantBits() > 63) return std::nullopt;
    return value.getExtValue();
  }

  static std::optional<Term> plus(std::optional<Term> a, std::optional<Term> b) {
    if (!a || !b || (a->param && b->param)) return std::nullopt;
    return Term{a->param ? a->param : b->param, a->offset + b->offset};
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

  /// Breaks cycles through a loop limit that names a loop variable (`i < i + 1`).
  struct DepthGuard {
    unsigned &depth;
    explicit DepthGuard(unsigned &d) : depth(d) { ++depth; }
    ~DepthGuard() { --depth; }
  };
  static constexpr unsigned kMaxDepth = 64;

  clang::ASTContext &_C;
  clang::ParentMap _PM;
  mutable unsigned _Depth = 0;
  std::map<const clang::ParmVarDecl *, unsigned> _Position;
  std::set<unsigned> _Raised; ///< Params increased, stepped or reassigned.
};

} // namespace

IndexUsage analyzeIndexUsage(const clang::FunctionDecl *func, clang::ASTContext &context) {
  clang::Stmt *body = func->getBody();
  if (!body) return {};
  Analyzer analyzer(func, context);
  analyzer.TraverseStmt(body);
  return analyzer.finish();
}
