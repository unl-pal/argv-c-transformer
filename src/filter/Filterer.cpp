// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "include/Filterer.hpp"
#include "StageRunner.hpp"
#include "FilterAction.hpp"
#include "ClangToolUtils.hpp"
#include "CliArgs.hpp"
#include "DebugLog.hpp"
#include "WorkerPool.hpp"

#include <clang/AST/Type.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Rewrite/Core/Rewriter.h>
#include <clang/Tooling/CommonOptionsParser.h>
#include <clang/Tooling/Tooling.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <llvm/Support/Error.h>
#include <llvm/Support/raw_ostream.h>
#include <string>
#include <unistd.h>

const std::string defaultDatabaseDir = "repos";
/// Per-file wall-clock budget for the isolated filter child, in seconds.
const int defaultFileTimeoutSecs = 60;

Filterer::Filterer(std::string configFile, std::string inputPath) {
  configuration.databaseDir = defaultDatabaseDir;
  configuration.fileTimeoutSecs = defaultFileTimeoutSecs;
  configuration.nproc = 0;
  configuration.cleanOutput = false;
  if (!configFile.empty()) parseConfigFile(configFile);
  if (configuration.filterDir.empty())
    configuration.filterDir = inputBaseName(configuration.databaseDir) + "-filtered";
  if (!inputPath.empty()) {
    configuration.databaseDir = inputPath;
    configuration.filterDir = inputBaseName(inputPath) + "-filtered";
  }
  configureSysroot(config.sysroot);
};

void Filterer::parseConfigFile(std::string configFile) {
  config = parsePipelineConfig(configFile);

  if (!config.databaseDir.empty()) configuration.databaseDir = config.databaseDir;
  if (!config.filterDir.empty()) configuration.filterDir = config.filterDir;

  globalDebugLevel() = config.fileSettings.at("debugLevel");
  configuration.fileTimeoutSecs = config.fileSettings.at("fileTimeoutSecs");
  configuration.fileMemoryMB = config.fileSettings.at("fileMemoryMB");
  configuration.nproc = config.fileSettings.at("nproc");
  configuration.cleanOutput = config.fileSettings.at("cleanOutput") != 0;

  if (globalDebugLevel() >= 1) {
    std::string dump = "[filter] loaded config: " + configFile;
    for (const auto &[k, v] : config.fileSettings)
      dump += "\n  " + k + " = " + std::to_string(v);
    for (const auto &[k, range] : config.complexity)
      dump += "\n  " + k + " = " + std::to_string(range.first) + "," + std::to_string(range.second);
    for (const auto &[k, gate] : config.features)
      dump += "\n  " + k + " = " +
              (gate == FeatureGate::Require  ? "require"
               : gate == FeatureGate::Forbid ? "forbid"
                                             : "ignore");
    debugLog(1, dump);
  }
}

bool Filterer::checkPotentialFile(std::string fileName) {
  std::ifstream file(fileName);
  if (!file.is_open()) {
    debugLog(0, "Failed to open file: " + fileName);
    return false;
  }

  std::string line;
  int count = 0;
  while (std::getline(file, line)) {
    if (!line.empty()) count++;
  }

  if (count < config.fileSettings.at("minFileLoC")) {
    debugLog(1, "[filter] skipped (LoC " + std::to_string(count) + " < minFileLoC " +
                    std::to_string(config.fileSettings.at("minFileLoC")) + "): " + fileName);
    return false;
  }
  if (count > config.fileSettings.at("maxFileLoC")) {
    debugLog(1, "[filter] skipped (LoC " + std::to_string(count) + " > maxFileLoC " +
                    std::to_string(config.fileSettings.at("maxFileLoC")) + "): " + fileName);
    return false;
  }
  return true;
}

// Mirror the input's path under filterDir by stripping the databaseDir
// prefix; relative() handles absolute and relative inputs uniformly.
// relative() yields "." when the input path IS the file (single-file mode).
std::filesystem::path Filterer::outputPath(std::filesystem::path oldPath) {
  std::filesystem::path relPath = std::filesystem::relative(oldPath, configuration.databaseDir);
  if (relPath.empty() || *relPath.begin() == ".." || relPath == ".") relPath = oldPath.filename();
  return std::filesystem::path(configuration.filterDir) / relPath;
}

bool Filterer::filterFile(std::filesystem::path oldPath) {
  std::filesystem::path newPath = outputPath(oldPath);

  // Hard guard: never write over the source, whatever the path arithmetic.
  if (std::filesystem::weakly_canonical(oldPath) == std::filesystem::weakly_canonical(newPath)) {
    debugLog(0, "Refusing to overwrite source file: " + oldPath.string());
    return false;
  }

  std::filesystem::create_directories(newPath.parent_path());
  std::error_code ec;
  llvm::raw_fd_ostream output(llvm::StringRef(newPath.string()), ec);
  if (ec) {
    debugLog(0, "Cannot open output file " + newPath.string() + ": " + ec.message());
    return false;
  }

  std::vector<std::string> includeDirs = collectLocalIncludeDirs(oldPath, *headerIndex);

  FrontendFactoryWithArgs factory(&config.complexity, &config.features, output,
                                  havocBoundsFromConfig(config));
  bool ran = runToolOnFile(oldPath.string(), factory, includeDirs);
  output.close();
  if (!ran) {
    debugLog(1, "[filter] clang tool failed on: " + oldPath.string());
    // The stream above already created/truncated newPath.
    cleanupPartialOutput(oldPath);
    return false;
  }
  return true;
}

void Filterer::cleanupPartialOutput(std::filesystem::path oldPath) {
  std::filesystem::path newPath = outputPath(oldPath);
  // The same guard filterFile applies before writing: when databaseDir and
  // filterDir resolve to one directory, the "partial output" is the input.
  if (std::filesystem::weakly_canonical(oldPath) == std::filesystem::weakly_canonical(newPath))
    return;
  std::error_code ec;
  std::filesystem::remove(newPath, ec);
}

int Filterer::run() {
  auto startTime = std::chrono::steady_clock::now();
  checkOrCleanOutputDir(configuration.filterDir, {configuration.databaseDir},
                        configuration.cleanOutput);
  std::vector<std::filesystem::path> found;
  debugLog(1, "[filter] scanning: " + configuration.databaseDir);
  collectCFiles(configuration.databaseDir, "filter", found);
  int filesFound = static_cast<int>(found.size());
  debugLog(1, "[filter] found " + std::to_string(filesFound) + " .c file(s)");

  // Built once and reused for every file below, so resolving local
  // #includes to -iquote paths doesn't re-walk databaseDir per file.
  headerIndex.emplace(configuration.databaseDir);

  std::vector<std::filesystem::path> toProcess;
  for (const std::filesystem::path &file : found) {
    debugLog(1, "[filter] file: " + file.string());
    if (checkPotentialFile(file.string())) toProcess.push_back(file);
  }
  int passed = static_cast<int>(toProcess.size());

  WorkerPoolResult result = runStagePool(
      "filter", toProcess, configuration.nproc, configuration.fileTimeoutSecs,
      configuration.fileMemoryMB, [this](const std::filesystem::path &p) { return filterFile(p); },
      [this](const std::filesystem::path &p) { cleanupPartialOutput(p); });

  std::cout << "\n=== Filter summary ===\n"
            << "  Files found:            " << filesFound << "\n"
            << "  Passed pre-filter:      " << passed << "\n"
            << "  Skipped (pre-filter):   " << (filesFound - passed) << "\n"
            << "  Files filtered:         " << result.produced << "\n"
            << "  Declined (no output):   " << result.declined << "\n"
            << "  Failed:                 " << result.failed << "\n"
            << "  Time elapsed:           "
            << formatElapsed(std::chrono::steady_clock::now() - startTime) << std::endl;
  return result.produced;
}
