// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "MainGenConsumer.hpp"

#include "DebugLog.hpp"
#include "HarnessHeaderData.hpp"
#include "HavocCallsVisitor.hpp"
#include "HavocPolicy.hpp"
#include "IndexUsage.hpp"
#include "VerifierNames.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>
#include <llvm/ADT/STLExtras.h>
#include <llvm/Support/Casting.h>
#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <vector>

MainGenConsumer::MainGenConsumer(std::shared_ptr<std::set<std::string>> discardedFunctions,
                                 std::shared_ptr<std::set<std::string>> neededFwdDecls,
                                 clang::Rewriter &rewriter, const HavocBounds &havoc)
    : _DiscardedFunctions(discardedFunctions), _NeededFwdDecls(neededFwdDecls), _Rewriter(rewriter),
      _Havoc(havoc) {}

void MainGenConsumer::HandleTranslationUnit(clang::ASTContext &Context) {
  clang::SourceManager &mgr = Context.getSourceManager();

  std::set<const clang::FunctionDecl *> nonCallRefs =
      collectNonCallReferences(Context, *_DiscardedFunctions);

  std::vector<const clang::FunctionDecl *> defined;
  for (clang::Decl *decl : Context.getTranslationUnitDecl()->decls()) {
    const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!func || func->isImplicit() || !mgr.isInMainFile(func->getLocation()))
      continue; // implicit decls (e.g. log() named by `T *log;`, T unknown) have no text to remove
    if (func->isMain())
      _Rewriter.ReplaceText(func->getNameInfo().getSourceRange(), "original_main");
    if (func->isThisDeclarationADefinition()) {
      defined.push_back(func);
      continue;
    }
    // Direct calls never survive havocking, so only a non-call reference needs the prototype.
    if (nonCallRefs.count(func->getCanonicalDecl())) continue;
    clang::SourceLocation semiLoc = clang::Lexer::findLocationAfterToken(
        func->getEndLoc(), clang::tok::semi, mgr, Context.getLangOpts(), false);
    if (semiLoc.isValid()) _Rewriter.RemoveText(clang::SourceRange(func->getBeginLoc(), semiLoc));
  }

  std::string harness;
  for (const clang::FunctionDecl *func : defined) {
    if (_DiscardedFunctions->count(func->getNameAsString())) {
      // body is already `;`; keep that prototype if something still names the function
      if (!nonCallRefs.count(func->getCanonicalDecl()))
        _Rewriter.RemoveText(func->getSourceRange());
      debugLog(2, "[transform] " + func->getNameAsString() + " discarded; not harnessed");
      continue;
    }
    if (func->isMain()) {
      harness += harnessBlock(genMainHarness(func));
      continue;
    }
    if (func->isVariadic()) {
      debugLog(2, "[transform] variadic functions unsupported; " + func->getNameAsString() +
                      " not harnessed");
      continue;
    }
    HarnessCall call = genCallHarness(func, Context);
    if (!call.viable) {
      debugLog(2, "[transform] unsupported parameter type; " + func->getNameAsString() +
                      " not harnessed");
      continue;
    }
    harness +=
        harnessBlock(call.prologue + "  " + func->getNameAsString() + "(" + call.args + ");\n");
  }

  // unreach-call stub: every benchmark names reach_error
  std::string mainFn =
      "\nint main(void) {\n" + harness + "  if (0) reach_error();\n  return 0;\n}\n";
  _Rewriter.InsertTextBefore(mgr.getLocForEndOfFile(mgr.getMainFileID()), mainFn);

  // emitted here, not the shared header, so bounds survive hand-editing of the .c
  std::string prelude = "#define __HAVOC_ARGC_MIN " + std::to_string(_Havoc.argcMin) + "\n" +
                        "#define __HAVOC_ARGC_MAX " + std::to_string(_Havoc.argcMax) + "\n" +
                        "#define __HAVOC_STR_MAX " + std::to_string(_Havoc.strMax) + "\n" +
                        "#define __HAVOC_BLOCK_MAX " + std::to_string(_Havoc.blockMax) + "\n" +
                        "#define __HAVOC_ARRAY_ELEMS " + std::to_string(_Havoc.arrayElems) + "\n" +
                        "#include \"" + std::string(kArgvCHarnessHeaderName) + "\"\n";

  // also populated by HavocCallsVisitor; must run after both
  std::string fwdDecls;
  for (const std::string &decl : *_NeededFwdDecls)
    fwdDecls += decl + ";\n";
  if (!fwdDecls.empty()) prelude += fwdDecls;

  _Rewriter.InsertTextBefore(mgr.translateLineCol(mgr.getMainFileID(), 1, 1), prelude + "\n");
}

namespace {

/**
 * @brief Grows each pointer param's storage to the constant indices in @p usage;
 * never below the shape's default, since other accesses may go unseen.
 */
void sizeFromIndices(std::vector<PointerPlan> &plans, const IndexUsage &usage,
                     const HavocBounds &havoc) {
  for (auto [pos, need] : usage.minElems) {
    PointerPlan &plan = plans[pos];
    if (!plan.viable || plan.shape == PointerShape::Opaque) continue;
    if (plan.shape == PointerShape::CString)
      need += 1; // the fill terminates the last byte, so keep the indexed ones nondet
    if (need > storageElementCount(plan, havoc).value) plan.elems = need;
  }
}

/**
 * @brief What an integer param must stay below for each index in @p links to
 * stay inside its target: the tightest literal limit, and the tightest per
 * macro, so the benchmark can still be retuned. A link with no room left is
 * dropped: every value overflows, and a clamp would hide that.
 */
std::vector<std::string> linkLimits(const std::map<IndexTarget, int64_t> &links,
                                    const std::vector<PointerPlan> &plans,
                                    const HavocBounds &havoc) {
  std::optional<int64_t> tightest;
  std::vector<std::pair<std::string, int64_t>> macros; // macro -> largest offset
  for (const auto &[target, offset] : links) {
    if (!target.pointer && !havoc.clampFixedArrays) continue;
    ElementCount count = target.pointer ? storageElementCount(plans[*target.pointer], havoc)
                                        : ElementCount{target.elems, ""};
    int64_t room = static_cast<int64_t>(count.value) - offset;
    if (room <= 0) continue;
    if (count.macro.empty()) {
      tightest = std::min(tightest.value_or(room), room);
      continue;
    }
    auto seen = std::find_if(macros.begin(), macros.end(),
                             [&](const auto &macro) { return macro.first == count.macro; });
    if (seen == macros.end()) macros.emplace_back(count.macro, offset);
    else
      seen->second = std::max(seen->second, offset);
  }
  std::vector<std::string> limits;
  if (tightest) limits.push_back(std::to_string(*tightest));
  for (const auto &[macro, offset] : macros)
    limits.push_back(offset == 0 ? macro
                                 : "(" + macro + (offset > 0 ? " - " : " + ") +
                                       std::to_string(offset > 0 ? offset : -offset) + ")");
  return limits;
}

} // namespace

MainGenConsumer::HarnessCall MainGenConsumer::genCallHarness(const clang::FunctionDecl *func,
                                                             clang::ASTContext &Context) {
  const clang::SourceManager &mgr = Context.getSourceManager();
  HarnessCall call;

  // classified up front: a pointer in the list changes integer synthesis below
  std::vector<PointerPlan> plans;
  bool anyPointer = false;
  for (const clang::ParmVarDecl *parm : func->parameters()) {
    PointerPlan plan;
    if (!verifierSuffixForType(parm->getOriginalType())) {
      plan = planPointer(parm->getOriginalType(), mgr, _Havoc);
      if (!plan.viable) return call;
      anyPointer = true;
    }
    plans.push_back(plan);
  }

  IndexUsage usage = analyzeIndexUsage(func, Context);
  if (anyPointer) sizeFromIndices(plans, usage, _Havoc);

  unsigned counter = _LocalCounter;
  for (size_t i = 0; i < plans.size(); ++i) {
    const clang::ParmVarDecl *parm = func->parameters()[i];
    clang::QualType declared = parm->getOriginalType();
    if (!call.args.empty()) call.args += ", ";

    std::optional<std::string> suffix = verifierSuffixForType(declared);
    if (!suffix) {
      std::string local = "__h" + std::to_string(counter++);
      PointerStorage store = renderPointerStorage(plans[i], local, parm->getType().getAsString());
      call.prologue += store.decls;
      call.args += store.arg;
      if (!plans[i].fwdDecl.empty()) _NeededFwdDecls->insert(plans[i].fwdDecl);
      continue;
    }

    std::vector<std::string> limits;
    if (_Havoc.clampIntegers && _Havoc.clampSite == ClampSite::Entry && isIndexInteger(declared))
      if (auto links = usage.links.find(i); links != usage.links.end())
        limits = linkLimits(links->second, plans, _Havoc);
    if (!limits.empty()) {
      std::string local = "__h" + std::to_string(counter++);
      call.prologue += "  " + declared.getUnqualifiedType().getAsString() + " " + local +
                       " = __VERIFIER_nondet_" + *suffix + "();\n  if (";
      if (declared->isSignedIntegerType()) call.prologue += local + " < 0 || ";
      for (size_t l = 0; l < limits.size(); ++l)
        call.prologue += (l ? " || " : "") + local + " >= " + limits[l];
      call.prologue += ") abort();\n";
      call.args += local;
      continue;
    }
    call.args += "__VERIFIER_nondet_" + *suffix + "()";
  }

  if (_Havoc.clampIntegers && _Havoc.clampSite == ClampSite::Access)
    guardAccesses(func, usage, plans, Context);

  _LocalCounter = counter;
  call.viable = true;
  return call;
}

namespace {

/**
 * @brief The statement directly inside a block that evaluates @p site every time it runs, so a
 * guard can go ahead of it; null when @p site is conditional within it (a loop condition, an
 * @c && operand, a @c ?: arm, an unbraced body).
 */
const clang::Stmt *guardableStatement(const clang::Stmt *site, const clang::ParentMap &PM) {
  for (const clang::Stmt *child = site, *parent = PM.getParent(site); parent;
       child = parent, parent = PM.getParent(parent)) {
    if (llvm::isa<clang::CompoundStmt>(parent)) return child;
    if (const auto *binary = llvm::dyn_cast<clang::BinaryOperator>(parent)) {
      if (binary->isLogicalOp() && child == binary->getRHS()) return nullptr;
    } else if (const auto *cond = llvm::dyn_cast<clang::AbstractConditionalOperator>(parent)) {
      if (child != cond->getCond()) return nullptr;
    } else if (const auto *ifStmt = llvm::dyn_cast<clang::IfStmt>(parent)) {
      if (child != ifStmt->getCond()) return nullptr;
    } else if (const auto *switchStmt = llvm::dyn_cast<clang::SwitchStmt>(parent)) {
      if (child != switchStmt->getCond()) return nullptr;
    } else if (llvm::isa<clang::StmtExpr>(parent) ||
               !llvm::isa<clang::Expr, clang::DeclStmt, clang::ReturnStmt>(parent)) {
      return nullptr;
    }
  }
  return nullptr;
}

/// True if an enclosing call of @p site is one the transform rewrites, erasing @p site with it.
bool insideRewrittenCall(const clang::Stmt *site, const clang::ParentMap &PM,
                         clang::ASTContext &context, const HavocBounds &havoc) {
  for (const clang::Stmt *parent = PM.getParent(site); parent; parent = PM.getParent(parent))
    if (const auto *call = llvm::dyn_cast<clang::CallExpr>(parent))
      if (isRewrittenCall(call, context, havoc)) return true;
  return false;
}

/// The whitespace before @p loc on its line, or nullopt if anything else precedes it.
std::optional<std::string> lineIndent(clang::SourceLocation loc, const clang::SourceManager &mgr) {
  auto [file, offset] = mgr.getDecomposedLoc(loc);
  llvm::StringRef buffer = mgr.getBufferData(file);
  size_t start = buffer.rfind('\n', offset);
  start = start == llvm::StringRef::npos ? 0 : start + 1;
  llvm::StringRef indent = buffer.slice(start, offset);
  if (indent.find_first_not_of(" \t") != llvm::StringRef::npos) return std::nullopt;
  return indent.str();
}

} // namespace

void MainGenConsumer::guardAccesses(const clang::FunctionDecl *func, const IndexUsage &usage,
                                    const std::vector<PointerPlan> &plans,
                                    clang::ASTContext &Context) {
  const clang::SourceManager &mgr = Context.getSourceManager();
  const clang::LangOptions &opts = Context.getLangOpts();
  clang::ParentMap PM(func->getBody());
  std::set<std::pair<const clang::Stmt *, std::string>> emitted;
  for (const LinkedAccess &access :
       llvm::reverse(usage.accesses)) { // inserts at one spot stack in reverse
    if (!access.target.pointer && !_Havoc.clampFixedArrays) continue;
    ElementCount count = access.target.pointer
                             ? storageElementCount(plans[*access.target.pointer], _Havoc)
                             : ElementCount{access.target.elems, ""};
    if (static_cast<int64_t>(count.value) - access.offset <= 0)
      continue; // no value fits, so leave the overflow visible
    clang::SourceRange range = access.index->getSourceRange();
    if (range.getBegin().isMacroID() || range.getEnd().isMacroID()) {
      debugLog(2, "[transform] index spelled in a macro; access in " + func->getNameAsString() +
                      " left unguarded");
      continue;
    }
    if (insideRewrittenCall(access.site, PM, Context, _Havoc)) continue; // the access is gone
    std::string index =
        clang::Lexer::getSourceText(clang::CharSourceRange::getTokenRange(range), mgr, opts).str();
    const clang::ParmVarDecl *param = func->getParamDecl(access.param);
    std::string bad;
    if (param->getType()->isSignedIntegerType()) bad = param->getNameAsString() + " < 0 || ";
    bad += "(" + index + ")" + (access.length ? " > " : " >= ") + count.spelling();

    const clang::Stmt *stmt = guardableStatement(access.site, PM);
    if (stmt && stmt->getBeginLoc().isMacroID()) stmt = nullptr;
    if (!emitted.insert({stmt ? stmt : access.index, bad}).second)
      continue; // a length shared by two buffers
    if (!stmt) {
      _Rewriter.InsertTextBefore(range.getBegin(), "__HAVOC_GUARD(" + bad + ", ");
      _Rewriter.InsertTextAfterToken(range.getEnd(), ")");
      continue;
    }
    std::optional<std::string> indent = lineIndent(stmt->getBeginLoc(), mgr);
    _Rewriter.InsertTextBefore(stmt->getBeginLoc(),
                               "if (" + bad + ") abort();" + (indent ? "\n" + *indent : " "));
  }
}

std::string MainGenConsumer::genMainHarness(const clang::FunctionDecl *mainFn) {
  unsigned numParams = mainFn->getNumParams();

  if (numParams == 0) return "  original_main();\n";

  std::string body;
  body += "  int argc = __HAVOC_ARGC();\n";
  body += "  original_main(argc, __havoc_argv_fill(argc));\n";
  return body;
}

std::string MainGenConsumer::harnessBlock(const std::string &statements) {
  std::string block = "  {\n";
  size_t start = 0;
  while (start < statements.size()) {
    size_t end = statements.find('\n', start);
    if (end == std::string::npos) end = statements.size() - 1;
    block += "  " + statements.substr(start, end - start + 1);
    start = end + 1;
  }
  return block + "  }\n";
}

namespace {

/**
 * @brief Collects in-file functions named anywhere but a direct call, e.g. as a
 * function pointer or a callback passed to a library call.
 *
 * Skips the whole subtree of a call to an in-file function, not just its callee:
 * HavocCallsVisitor replaces or discards that call's entire text, arguments
 * included. Also skips the bodies of discarded functions.
 */
class NonCallReferenceCollector : public clang::RecursiveASTVisitor<NonCallReferenceCollector> {
public:
  NonCallReferenceCollector(clang::SourceManager &mgr,
                            const std::set<std::string> &discardedFunctions,
                            std::set<const clang::FunctionDecl *> &referenced)
      : _Mgr(mgr), _Discarded(discardedFunctions), _Referenced(referenced) {}

  bool TraverseFunctionDecl(clang::FunctionDecl *decl) {
    bool wasDiscarded = _InDiscardedBody;
    _InDiscardedBody =
        decl->doesThisDeclarationHaveABody() && _Discarded.count(decl->getNameAsString()) != 0;
    bool result = RecursiveASTVisitor::TraverseFunctionDecl(decl);
    _InDiscardedBody = wasDiscarded;
    return result;
  }

  bool TraverseCallExpr(clang::CallExpr *call) {
    const clang::FunctionDecl *callee = call->getDirectCallee();
    if (callee && _Mgr.isInMainFile(_Mgr.getFileLoc(callee->getLocation())))
      return true; // whole call is havocked or rejected away; nothing inside it survives
    return RecursiveASTVisitor::TraverseCallExpr(call);
  }

  bool VisitDeclRefExpr(clang::DeclRefExpr *ref) {
    if (_InDiscardedBody) return true;
    if (const auto *func = llvm::dyn_cast<clang::FunctionDecl>(ref->getDecl()))
      _Referenced.insert(func->getCanonicalDecl());
    return true;
  }

private:
  clang::SourceManager &_Mgr;
  const std::set<std::string> &_Discarded;
  std::set<const clang::FunctionDecl *> &_Referenced;
  bool _InDiscardedBody = false;
};

} // namespace

std::set<const clang::FunctionDecl *>
MainGenConsumer::collectNonCallReferences(clang::ASTContext &Context,
                                          const std::set<std::string> &discardedFunctions) {
  std::set<const clang::FunctionDecl *> referenced;
  NonCallReferenceCollector(Context.getSourceManager(), discardedFunctions, referenced)
      .TraverseDecl(Context.getTranslationUnitDecl());
  return referenced;
}
