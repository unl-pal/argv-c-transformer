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

/// The condition of a branch, loop or conditional operator; null for anything else.
const clang::Expr *condOf(const clang::Stmt *S) {
  if (const auto *s = llvm::dyn_cast<clang::IfStmt>(S)) return s->getCond();
  if (const auto *s = llvm::dyn_cast<clang::WhileStmt>(S)) return s->getCond();
  if (const auto *s = llvm::dyn_cast<clang::DoStmt>(S)) return s->getCond();
  if (const auto *s = llvm::dyn_cast<clang::ForStmt>(S)) return s->getCond();
  if (const auto *s = llvm::dyn_cast<clang::ConditionalOperator>(S)) return s->getCond();
  return nullptr;
}

const clang::Stmt *loopBody(const clang::Stmt *S) {
  if (const auto *s = llvm::dyn_cast<clang::WhileStmt>(S)) return s->getBody();
  if (const auto *s = llvm::dyn_cast<clang::DoStmt>(S)) return s->getBody();
  if (const auto *s = llvm::dyn_cast<clang::ForStmt>(S)) return s->getBody();
  return nullptr;
}

/// True if @p S names a pointer or array variable anywhere inside it.
bool mentionsPointer(const clang::Stmt *S) {
  if (!S) return false;
  if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(S))
    if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
      return var->getType()->isAnyPointerType() || var->getType()->isArrayType();
  return std::any_of(S->child_begin(), S->child_end(), mentionsPointer);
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
    auto [use, parent] = climb(E);
    if (std::optional<unsigned> pointer = pointerParam(E->getDecl())) {
      checkEscape(*pointer, use, parent);
      return true;
    }
    std::optional<unsigned> integer = intParam(E->getDecl());
    if (!integer) return true;
    if (writeOf(use, parent) == Write::Raises) _Raised.insert(*integer);
    if (reachesPointerAccess(E)) usage.reaching.insert(*integer);
    return true;
  }

  IndexUsage finish() {
    for (unsigned integer : _Raised) {
      if (!usage.links.erase(integer)) continue;
      usage.conclusive = false; // its indices no longer bound it, but it still reaches them
      usage.reaching.insert(integer);
    }
    return usage;
  }

  IndexUsage usage;

private:
  /// Records an access into @p base at @p index (null for element 0) at @p site.
  void access(const clang::Expr *base, const clang::Expr *index, const clang::Stmt *site) {
    std::optional<IndexTarget> target = resolve(base);
    std::optional<Term> max = index ? upper(index, site) : Term{};
    if (!max) {
      if ((target && target->pointer) || mentionsIntParam(index)) inconclusive();
      return;
    }
    if (!target) {
      if (max->param) inconclusive(); // an integer indexes storage of unknown size
      return;
    }
    record(*target, *max);
  }

  /// Records an index reaching @p max into @p target: a link for its integer param, and the
  /// elements a pointer param must hold.
  void record(const IndexTarget &target, const Term &max) {
    if (max.param) {
      int64_t &largest = usage.links[*max.param].try_emplace(target, max.offset).first->second;
      largest = std::max(largest, max.offset);
    }
    if (!target.pointer) return;
    if (!max.param && max.offset < 0) return inconclusive();
    if (max.offset < 0) return;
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
        if (length && length->param) record(*target, {length->param, length->offset - 1});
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

  /// Marks the analysis inconclusive unless @p use of pointer param @p pointer is one the access
  /// visitors account for: indexed, dereferenced, compared, tested, or passed to a direct call.
  void checkEscape(unsigned pointer, const clang::Stmt *use, const clang::Stmt *parent) {
    if (!parent ||
        llvm::isa<clang::CompoundStmt, clang::ArraySubscriptExpr, clang::MemberExpr>(parent))
      return;
    if (const auto *unary = llvm::dyn_cast<clang::UnaryOperator>(parent)) {
      if (unary->getOpcode() != clang::UO_Deref && unary->getOpcode() != clang::UO_LNot)
        inconclusive();
      return;
    }
    if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(parent)) {
      if (binary->isComparisonOp() || binary->isLogicalOp()) return;
      if (binary->getOpcode() == clang::BO_Sub &&
          stripped(binary->getRHS())->getType()->isAnyPointerType())
        return; // pointer difference
      const auto *deref = llvm::dyn_cast_or_null<clang::UnaryOperator>(climb(binary).second);
      if (binary->getOpcode() != clang::BO_Add || !deref || deref->getOpcode() != clang::UO_Deref)
        inconclusive();
      return;
    }
    if (llvm::isa<clang::IfStmt, clang::WhileStmt, clang::DoStmt, clang::ForStmt,
                  clang::ConditionalOperator>(parent)) {
      if (condOf(parent) != use) inconclusive();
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
      if (isLibraryCallee(callee)) usage.passedToLibrary.insert(pointer); // may read on
      return; // an in-file call is havocked away
    }
    inconclusive();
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

  /// True if @p use sits in an index, a pointer offset or a library call's arguments alongside a
  /// pointer or array, or in the condition of a loop whose body uses one.
  bool reachesPointerAccess(const clang::Stmt *use) const {
    for (const clang::Stmt *child = use, *up = _PM.getParent(use); up;
         child = up, up = _PM.getParent(up)) {
      if (const auto *subscript = llvm::dyn_cast<clang::ArraySubscriptExpr>(up))
        return subscript->getIdx() == child;
      if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(up);
          binary && binary->isAdditiveOp() && binary->getType()->isAnyPointerType())
        return true;
      if (const auto *call = llvm::dyn_cast<clang::CallExpr>(up)) {
        const clang::FunctionDecl *callee = call->getDirectCallee();
        if (callee && !isLibraryCallee(callee)) return false; // an in-file call, havocked away
        return std::any_of(call->arg_begin(), call->arg_end(), [&](const clang::Expr *arg) {
          return arg != child && mentionsPointer(arg);
        });
      }
      if (const clang::Stmt *body = loopBody(up))
        return condOf(up) == child && mentionsPointer(body);
      if (!llvm::isa<clang::Expr>(up)) return false;
    }
    return false;
  }

  /// True if @p S names an integer param anywhere inside it.
  bool mentionsIntParam(const clang::Stmt *S) const {
    if (!S) return false;
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(S))
      return intParam(ref->getDecl()).has_value();
    return std::any_of(S->child_begin(), S->child_end(),
                       [&](const clang::Stmt *child) { return mentionsIntParam(child); });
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

  void inconclusive() { usage.conclusive = false; }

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
  std::set<unsigned> _Raised; ///< Integer params increased or reassigned.
};

} // namespace

IndexUsage analyzeIndexUsage(const clang::FunctionDecl *func, clang::ASTContext &context) {
  clang::Stmt *body = func->getBody();
  if (!body) return {};
  Analyzer analyzer(func, context);
  analyzer.TraverseStmt(body);
  return analyzer.finish();
}
