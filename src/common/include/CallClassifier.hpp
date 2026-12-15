// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "HavocBounds.hpp"
#include "HavocPolicy.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Expr.h>
#include <clang/Basic/SourceLocation.h>
#include <optional>
#include <string>

/// How a call to a function declared in the file is havocked.
struct HavocAction {
  enum class Mode { Erase, Inline, Pointer, Reject } mode;
  std::string replacement;     // Inline only.
  PointerPlan plan;            // Pointer only.
  clang::CharSourceRange text; // Inline, and Erase inside a macro: the file text to replace.
};

/**
 * @brief Decides whether @p E is havocked, and into what: shared by the filter, which rejects a
 * function holding a @c Reject call, and the transform, which rewrites the rest.
 *
 * @return nullopt for a genuine library or verifier call, left alone. @c Mode::Reject for a call
 * that can't be havocked (an aggregate or non-viable pointer return, a call that would
 * initialize a pointer through an argument, a call with no single rewritable spelling).
 * Stateless, so callable repeatedly for the same call.
 *
 * @param localHeadersInlined Count a spelling in a project header as rewritable: true in the
 * filter, whose header closure copies those macros into the file before the transform runs.
 */
std::optional<HavocAction> classifyCall(const clang::CallExpr *E, clang::ASTContext &C,
                                        const HavocBounds &havoc, bool localHeadersInlined = false);
