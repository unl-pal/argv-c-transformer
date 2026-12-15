// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "CallClassifier.hpp"
#include "CountingVisitor.hpp"
#include "DebugLog.hpp"
#include "FilterFunctionsConsumer.hpp"
#include "HavocPolicy.hpp"
#include "VerifierNames.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <unordered_map>

namespace {

// The first call in @p func the transform could not havoc, or null if every call can be.
class UnhavockableCallFinder : public clang::RecursiveASTVisitor<UnhavockableCallFinder> {
public:
  UnhavockableCallFinder(clang::ASTContext &context, const HavocBounds &havoc)
      : _Context(context), _Havoc(havoc) {}

  const clang::CallExpr *find(const clang::FunctionDecl *func) {
    TraverseStmt(func->getBody());
    return _Found;
  }

  bool VisitCallExpr(clang::CallExpr *E) {
    std::optional<HavocAction> action =
        classifyCall(E, _Context, _Havoc, /*localHeadersInlined=*/true);
    if (action && action->mode == HavocAction::Mode::Reject) _Found = E;
    return !_Found;
  }

private:
  clang::ASTContext &_Context;
  const HavocBounds &_Havoc;
  const clang::CallExpr *_Found = nullptr;
};

} // namespace

FilterFunctionsConsumer::FilterFunctionsConsumer(
    std::shared_ptr<std::unordered_map<std::string, CountingVisitor::attributes>> toFilter,
    std::shared_ptr<std::vector<std::string>> toRemove,
    std::map<std::string, std::pair<int, int>> *complexityConfig,
    std::map<std::string, FeatureGate> *featureConfig, HavocBounds havoc)
    : _ToFilter(toFilter), _ToRemove(toRemove), _ComplexityConfig(complexityConfig),
      _FeatureConfig(featureConfig), _Havoc(havoc) {}

void FilterFunctionsConsumer::HandleTranslationUnit(clang::ASTContext &context) {
  FilterFunctions(context);
}

void FilterFunctionsConsumer::FilterFunctions(clang::ASTContext &context) {
  if (_ToFilter->empty()) return;

  // Build name → FunctionDecl* so the param-type check below can look up
  // the actual declaration for each function in _ToFilter.
  clang::SourceManager &mgr = context.getSourceManager();
  std::unordered_map<std::string, const clang::FunctionDecl *> declByName;
  for (clang::Decl *decl : context.getTranslationUnitDecl()->decls()) {
    const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (func && func->isThisDeclarationADefinition() && mgr.isInMainFile(func->getLocation()))
      declByName[func->getNameAsString()] = func;
  }

  for (const std::pair<const std::string, CountingVisitor::attributes> &func : *_ToFilter) {
    std::string key = func.first;
    const CountingVisitor::attributes &attr = func.second;
    if (key == "FileScope") continue;

    bool reject = false;
    for (const auto &[name, range] : *_ComplexityConfig) {
      int value = complexityField(attr.Complexity, name);
      if (value < range.first || value > range.second) {
        debugLog(2, "[filter] " + key + ": " + name + " = " + std::to_string(value) + " outside [" +
                        std::to_string(range.first) + "," + std::to_string(range.second) + "]");
        reject = true;
        break;
      }
    }
    if (!reject) {
      for (const auto &[name, gate] : *_FeatureConfig) {
        bool present = featureField(attr.Features, name);
        if ((gate == FeatureGate::Require && !present) ||
            (gate == FeatureGate::Forbid && present)) {
          debugLog(2, "[filter] " + key + ": feature gate '" + name + "' violated");
          reject = true;
          break;
        }
      }
    }
    if (reject) {
      _ToRemove->push_back(key);
      continue;
    }

    // All threshold checks passed; now check whether every parameter can be
    // synthesized: either it has a nondet equivalent, or planPointer can size a
    // havocked block for it. If any param type is unsupported (aggregate by
    // value, function pointer, ...), strip the body so HavocCallsVisitor can
    // still use the return type from the remaining declaration. main is exempt
    // here: its argc/argv params are handled specially by MainGenConsumer.
    if (!declByName.contains(key)) continue;
    const clang::FunctionDecl *decl = declByName.at(key);
    bool unsupported = false;
    if (key != "main") {
      for (auto parm : decl->parameters()) {
        clang::QualType declared = parm->getOriginalType();
        if (verifierSuffixForType(declared) ||
            planPointer(declared, mgr, _Havoc, /*localHeadersInlined=*/true).viable)
          continue;
        debugLog(2, "[filter] " + key + ": unsupported parameter type, body stripped");
        unsupported = true;
        break;
      }
    }
    // A call the transform can't havoc would discard the function there; decide it here.
    if (!unsupported) {
      if (const clang::CallExpr *call = UnhavockableCallFinder(context, _Havoc).find(decl)) {
        debugLog(2, "[filter] " + key + ": unhavockable call at " +
                        call->getExprLoc().printToString(mgr) + ", body stripped");
        unsupported = true;
      }
    }
    if (unsupported) _ToRemove->push_back(key);
  }
}
