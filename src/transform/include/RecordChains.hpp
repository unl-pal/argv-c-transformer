// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "HavocBounds.hpp"

#include <clang/AST/Decl.h>

/**
 * @brief Nodes the longest literal access chain in @p func reaches through one record type
 * repeated: @c n->next->next->v dereferences three nodes, so it needs 3. 0 when no chain
 * repeats a record. Chains through locals (@c q = n->next) and loops are not followed.
 */
unsigned longestRecordChain(const clang::FunctionDecl *func);

/// @p havoc with @c recursionDepth raised to cover @p func's longest chain; unchanged when 0.
HavocBounds withRecordChainFloor(HavocBounds havoc, const clang::FunctionDecl *func);
