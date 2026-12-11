// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "CountingConsumer.hpp"
#include "CountingVisitor.hpp"
#include "FilterAction.hpp"
#include "FilterFunctionsConsumer.hpp"
#include "HeaderClosure.hpp"
#include "RemoveConsumer.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/TemplateName.h>
#include <clang/AST/Type.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Frontend/MultiplexConsumer.h>
#include <clang/Lex/Preprocessor.h>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

FilterAction::FilterAction(std::map<std::string, std::pair<int, int>> *complexityConfig,
                           std::map<std::string, FeatureGate> *featureConfig,
                           llvm::raw_fd_ostream &output, HavocBounds havoc)
    : _ComplexityConfig(complexityConfig), _FeatureConfig(featureConfig), _Rewriter(),
      _Output(output), _Havoc(havoc), _ClosureState(std::make_shared<HeaderClosureState>()) {}

std::unique_ptr<clang::ASTConsumer>
FilterAction::CreateASTConsumer(clang::CompilerInstance &compiler, llvm::StringRef /*filename*/) {
  compiler.createASTContext();

  auto toFilter = std::make_shared<std::unordered_map<std::string, CountingVisitor::attributes>>();
  auto toRemove = std::make_shared<std::vector<std::string>>();

  // unique_ptr can't be copied, so the vector must be moved into MultiplexConsumer.
  // Building a named local makes that std::move explicit and unambiguous.
  std::vector<std::unique_ptr<clang::ASTConsumer>> consumers;
  consumers.emplace_back(std::make_unique<CountingConsumer>(toFilter));
  consumers.emplace_back(std::make_unique<FilterFunctionsConsumer>(
      toFilter, toRemove, _ComplexityConfig, _FeatureConfig, _Havoc));
  consumers.emplace_back(std::make_unique<RemoveConsumer>(_Rewriter, toRemove));
  // Last: the closure's roots are the *surviving* bodies, so it needs the
  // reject list FilterFunctionsConsumer produces.
  consumers.emplace_back(
      std::make_unique<HeaderClosureConsumer>(_Rewriter, toRemove, _ClosureState));

  return std::make_unique<clang::MultiplexConsumer>(std::move(consumers));
}

bool FilterAction::BeginSourceFileAction(clang::CompilerInstance &compiler) {
  clang::SourceManager &mgr = compiler.getSourceManager();
  _Rewriter.setSourceMgr(mgr, compiler.getLangOpts());
  clang::SourceLocation start = mgr.getLocForStartOfFile(mgr.getMainFileID());
  if (mgr.getBufferData(mgr.getMainFileID()).starts_with("\xEF\xBB\xBF"))
    _Rewriter.RemoveText(start, 3); // a UTF-8 BOM is only skipped at offset 0; text goes above it
  // Registered here rather than in CreateASTConsumer so no directive or macro
  // is lexed before the callback is listening.
  clang::Preprocessor &pp = compiler.getPreprocessor();
  pp.addPPCallbacks(std::make_unique<LocalHeaderPP>(compiler.getSourceManager(), pp.getLangOpts(),
                                                    _Rewriter, _ClosureState));
  return clang::ASTFrontendAction::BeginSourceFileAction(compiler);
}

void FilterAction::EndSourceFileAction() {
  _Rewriter.getEditBuffer(getCompilerInstance().getSourceManager().getMainFileID()).write(_Output);
}

FrontendFactoryWithArgs::FrontendFactoryWithArgs(
    std::map<std::string, std::pair<int, int>> *complexityConfig,
    std::map<std::string, FeatureGate> *featureConfig, llvm::raw_fd_ostream &output,
    HavocBounds havoc)
    : _ComplexityConfig(complexityConfig), _FeatureConfig(featureConfig), _Output(output),
      _Havoc(havoc) {}

std::unique_ptr<clang::FrontendAction> FrontendFactoryWithArgs::create() {
  return std::make_unique<FilterAction>(_ComplexityConfig, _FeatureConfig, _Output, _Havoc);
}
