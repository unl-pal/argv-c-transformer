// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "ClangToolUtils.hpp"
#include "DebugLog.hpp"
#include "WorkerPool.hpp"

#include <filesystem>
#include <functional>
#include <iostream>
#include <string>
#include <vector>

/** @brief Appends every `.c` file at or under @p path to @p files; an unreadable directory is
 * logged and skipped. */
inline void collectCFiles(const std::filesystem::path &path, const std::string &label,
                          std::vector<std::filesystem::path> &files) {
  const std::string tag = "[" + label + "] ";
  if (!std::filesystem::exists(path)) {
    debugLog(1, tag + "path does not exist: " + path.string());
  } else if (std::filesystem::is_directory(path)) {
    try {
      for (const std::filesystem::directory_entry &entry :
           std::filesystem::directory_iterator(path))
        collectCFiles(entry.path(), label, files);
    } catch (const std::filesystem::filesystem_error &e) {
      debugLog(1, tag + "skipping unreadable directory " + path.string() + ": " + e.what());
    }
  } else if (std::filesystem::is_regular_file(path) && path.extension() == ".c") {
    files.push_back(path);
  } else {
    debugLog(3, tag + "ignored: " + path.filename().string());
  }
}

/**
 * @brief Runs @p process over @p files in a stage's worker pool.
 *
 * @param process Handles one file; false means it declined to produce output.
 * @param cleanup Removes the output of a file whose worker died.
 * @param nproc, fileMemoryMB The config values; 0 = auto.
 */
inline WorkerPoolResult runStagePool(const std::string &label,
                                     const std::vector<std::filesystem::path> &files, int nproc,
                                     int fileTimeoutSecs, int fileMemoryMB,
                                     std::function<bool(const std::filesystem::path &)> process,
                                     std::function<void(const std::filesystem::path &)> cleanup) {
  int workers = resolveWorkerCount(nproc);
  std::cout << "[" << label << "] processing " << files.size() << " file(s) with " << workers
            << " worker(s)" << std::endl;

  IsolatedWork work;
  work.child = [process](const std::filesystem::path &p) {
    bool produced = process(p);
    std::cout.flush();
    std::cerr.flush();
    _exit(produced ? kProducedExit : kDeclinedExit);
  };
  work.runInProcess = process;
  work.cleanupPartial = std::move(cleanup);
  work.debugLog = [label](int level, const std::string &msg) {
    debugLog(level, "[" + label + "] " + msg);
  };
  work.label = label;

  getResourceDir(); // resolved here so forked workers inherit it
  return runWorkerPool(files, workers, fileTimeoutSecs, work,
                       resolveMemoryLimitMB(fileMemoryMB, workers));
}
