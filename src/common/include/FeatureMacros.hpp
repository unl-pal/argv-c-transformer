// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include <cctype>
#include <clang/Basic/SourceManager.h>
#include <llvm/ADT/StringRef.h>

/** @brief True if defining @p name changes what system headers declare. */
inline bool isFeatureTestMacro(llvm::StringRef name) {
  static const char *const names[] = {
      "_GNU_SOURCE",      "_DEFAULT_SOURCE", "_BSD_SOURCE",       "_SVID_SOURCE",
      "_ATFILE_SOURCE",   "_REENTRANT",      "_THREAD_SAFE",      "_FILE_OFFSET_BITS",
      "_TIME_BITS",       "_POSIX_SOURCE",   "_POSIX_C_SOURCE",   "_XOPEN_SOURCE",
      "_ISOC99_SOURCE",   "_ISOC11_SOURCE",  "_LARGEFILE_SOURCE", "_LARGEFILE64_SOURCE",
      "_DARWIN_C_SOURCE", "_NETBSD_SOURCE",  "__EXTENSIONS__",    "_XOPEN_SOURCE_EXTENDED"};
  for (const char *known : names)
    if (name == known) return true;
  return name.starts_with("__STDC_WANT_");
}

/**
 * @brief Where generated text goes at the top of the main file: below the feature-test macros
 * the file defines ahead of its first include, which only take effect above every system header.
 *
 * @return Line 1 when the file opens with none.
 */
inline clang::SourceLocation topInsertLoc(const clang::SourceManager &mgr) {
  clang::FileID file = mgr.getMainFileID();
  llvm::StringRef buffer = mgr.getBufferData(file);
  size_t insertAt = 0;
  int depth = 0; // open #if blocks
  bool inComment = false, pending = false;
  for (size_t pos = 0; pos < buffer.size();) {
    size_t end = buffer.find('\n', pos);
    size_t next = end == llvm::StringRef::npos ? buffer.size() : end + 1;
    llvm::StringRef line = buffer.slice(pos, next).trim();
    pos = next;
    if (inComment) {
      inComment = !line.contains("*/");
      continue;
    }
    if (line.empty() || line.starts_with("//")) continue;
    if (line.starts_with("/*")) {
      inComment = !line.contains("*/");
      continue;
    }
    if (!line.consume_front("#")) break; // code
    line = line.ltrim();
    if (line.starts_with("if")) ++depth;
    else if (line.starts_with("endif"))
      --depth;
    else if (line.consume_front("define"))
      pending |= isFeatureTestMacro(line.ltrim().take_while(
          [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }));
    else if (line.starts_with("include"))
      break;
    if (depth < 0) break;
    if (pending && depth == 0) {
      insertAt = next;
      pending = false;
    }
  }
  return mgr.getLocForStartOfFile(file).getLocWithOffset(insertAt);
}
