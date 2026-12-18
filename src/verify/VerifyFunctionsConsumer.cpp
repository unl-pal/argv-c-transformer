// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "include/VerifyFunctionsConsumer.hpp"

#include "CountingVisitor.hpp"
#include "DebugLog.hpp"
#include "VerifierNames.hpp"

VerifyFunctionsConsumer::VerifyFunctionsConsumer(
    std::shared_ptr<std::unordered_map<std::string, CountingVisitor::attributes>> counts,
    std::shared_ptr<std::vector<std::string>> toRemove,
    std::map<std::string, std::pair<int, int>> *complexityConfig,
    std::map<std::string, FeatureGate> *featureConfig)
    : _Counts(counts), _ToRemove(toRemove), _ComplexityConfig(complexityConfig),
      _FeatureConfig(featureConfig) {}

void VerifyFunctionsConsumer::HandleTranslationUnit(clang::ASTContext &) {
  for (const auto &[name, attr] : *_Counts) {
    if (name == "FileScope" || name == "main" || isVerifierGenerated(name)) continue;

    if (std::optional<std::string> why =
            thresholdViolation(attr, *_ComplexityConfig, *_FeatureConfig)) {
      debugLog(2, "[verify] " + name + ": " + *why + " post-transform");
      _ToRemove->push_back(name);
    }
  }
}
