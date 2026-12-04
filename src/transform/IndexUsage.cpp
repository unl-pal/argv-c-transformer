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

/// What an access indexes: a pointer param, or an array of @c elems elements.
struct Target {
  std::optional<unsigned> pointer;
  uint64_t elems = 0;
};

class Analyzer : public clang::RecursiveASTVisitor<Analyzer> {
public:
  Analyzer(const clang::FunctionDecl *func, clang::ASTContext &C)
      : _C(C), _Body(func->getBody()), _PM(func->getBody()) {
    for (unsigned i = 0; i < func->getNumParams(); ++i) {
      _Params.push_back(func->getParamDecl(i));
      _Position[_Params.back()] = i;
      if (_Params.back()->getType()->isAnyPointerType()) _Pointers[_Params.back()] = i;
    }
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
    if (callee && isLibraryCallee(callee)) passedToExternal(E->arguments(), E);
    return true;
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *E) {
    const auto *var = llvm::dyn_cast<clang::VarDecl>(E->getDecl());
    if (!var) return true;
    const clang::Stmt *use = E;
    const clang::Stmt *parent = climb(use);
    if (auto ptr = _Pointers.find(var->getCanonicalDecl()); ptr != _Pointers.end()) {
      checkEscape(ptr->second, use, parent);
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
  /// Records an access into @p base at @p index (null for element 0) at @p site.
  void access(const clang::Expr *base, const clang::Expr *index, const clang::Stmt *site) {
    std::optional<Target> target = resolve(base);
    std::optional<Term> max = index ? upper(index, site) : Term{};
    if (!max) {
      if ((target && target->pointer) || mentionsIntParam(index)) inconclusive();
      return;
    }
    if (!target) {
      if (max->param) inconclusive(); // an integer indexes storage of unknown size
      return;
    }
    if (max->param) link(*target, max->param, max->offset);
    if (!target->pointer) return;
    if (!max->param && max->offset < 0) return inconclusive();
    if (max->offset >= 0) need(*target->pointer, static_cast<uint64_t>(max->offset) + 1);
  }

  /// Links every integer bounding one of @p args to each buffer among them: a length reaches index
  /// length - 1.
  template <typename Args> void passedToExternal(const Args &args, const clang::Stmt *site) {
    for (const clang::Expr *buffer : args) {
      std::optional<Target> target = resolve(buffer);
      if (!target) continue;
      for (const clang::Expr *arg : args) {
        std::optional<Term> length = arg == buffer ? std::nullopt : upper(arg, site);
        if (length && length->param) link(*target, length->param, length->offset - 1);
      }
    }
  }

  /// What @p base indexes: a pointer param, a constant-size array (local, global or field), or
  /// neither.
  std::optional<Target> resolve(const clang::Expr *base) const {
    base = stripped(base);
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(base))
      if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
        if (auto ptr = _Pointers.find(var->getCanonicalDecl()); ptr != _Pointers.end())
          return Target{ptr->second};
    const clang::ConstantArrayType *array = _C.getAsConstantArrayType(base->getType());
    if (!array || array->getSize().isZero()) return std::nullopt;
    return Target{std::nullopt, array->getSize().getZExtValue()};
  }

  void link(const Target &target, const clang::ParmVarDecl *index, int64_t offset) {
    usage.links[_Position.at(index)].insert({target.pointer, target.elems, offset});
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
      const clang::Stmt *sum = binary;
      const auto *deref = llvm::dyn_cast_or_null<clang::UnaryOperator>(climb(sum));
      if (binary->getOpcode() != clang::BO_Add || !deref || deref->getOpcode() != clang::UO_Deref)
        inconclusive();
      return;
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
    if (std::optional<int64_t> value = constant(E)) return Term{nullptr, *value};
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E)) {
      if (const auto *parm = llvm::dyn_cast<clang::ParmVarDecl>(ref->getDecl()))
        return _Position.count(parm) && isIntParam(parm) ? std::optional<Term>(Term{parm, 0})
                                                         : std::nullopt;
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
        return plus(upper(binary->getLHS(), site), Term{nullptr, -*by});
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
    if (!starts || !raises(loop->getInc(), var) || writesOutsideStep(loop, var))
      return std::nullopt;

    std::optional<Term> limit;
    forEachConjunct(loop->getCond(), [&](const clang::Expr *conjunct) {
      if (!limit) limit = conditionBound(conjunct, var);
    });
    return limit;
  }

  /// True if @p inc raises @p var by a positive constant.
  bool raises(const clang::Expr *inc, const clang::VarDecl *var) const {
    inc = stripped(inc);
    if (const auto *unary = llvm::dyn_cast_or_null<clang::UnaryOperator>(inc))
      return unary->isIncrementOp() && refersTo(unary->getSubExpr(), var);
    const auto *binary = llvm::dyn_cast_or_null<clang::CompoundAssignOperator>(inc);
    if (!binary || binary->getOpcode() != clang::BO_AddAssign || !refersTo(binary->getLHS(), var))
      return false;
    std::optional<int64_t> by = constant(binary->getRHS());
    return by && *by > 0;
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

  /// The largest value @p var takes while @p cond holds: @c var compared against a bound with
  /// @c <, @c <= or @c !=, either side.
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
    std::optional<Term> bound = upper(limit, cond);
    if (!bound) return std::nullopt;
    if (op == clang::BO_LT || op == clang::BO_NE) bound->offset -= 1;
    else if (op != clang::BO_LE)
      return std::nullopt;
    return bound;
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

  /// True if @p use sits in an index, a pointer offset or an external call's arguments alongside a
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
      }
      if (llvm::isa<clang::CallExpr>(up))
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

  /// True if @p E names a pointer or array variable anywhere inside it.
  bool mentionsPointer(const clang::Stmt *E) const {
    if (!E) return false;
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E))
      if (const auto *var = llvm::dyn_cast<clang::VarDecl>(ref->getDecl()))
        return var->getType()->isAnyPointerType() || var->getType()->isArrayType();
    return std::any_of(E->child_begin(), E->child_end(),
                       [&](const clang::Stmt *child) { return mentionsPointer(child); });
  }

  /// True if @p E names an integer param anywhere inside it.
  bool mentionsIntParam(const clang::Stmt *E) const {
    if (!E) return false;
    if (const auto *ref = llvm::dyn_cast<clang::DeclRefExpr>(E))
      if (const auto *parm = llvm::dyn_cast<clang::ParmVarDecl>(ref->getDecl()))
        return _Position.count(parm) && isIntParam(parm);
    return std::any_of(E->child_begin(), E->child_end(),
                       [&](const clang::Stmt *child) { return mentionsIntParam(child); });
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
  clang::Stmt *_Body;
  clang::ParentMap _PM;
  mutable unsigned _Depth = 0;
  std::vector<const clang::ParmVarDecl *> _Params;
  std::map<const clang::ParmVarDecl *, unsigned> _Position;
  std::map<const clang::VarDecl *, unsigned> _Pointers; ///< Pointer params.
  std::set<const clang::ParmVarDecl *> _Raised;         ///< Integer params increased or reassigned.
};

} // namespace

IndexUsageAnalyzer::IndexUsageAnalyzer(clang::ASTContext &context) : _Context(context) {}

IndexUsage IndexUsageAnalyzer::analyze(const clang::FunctionDecl *func) const {
  clang::Stmt *body = func->getBody();
  if (!body) return {};
  Analyzer analyzer(func, _Context);
  analyzer.TraverseStmt(body);
  return analyzer.finish();
}
