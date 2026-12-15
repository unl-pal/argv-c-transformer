// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "HavocPolicy.hpp"
#include "VerifierNames.hpp"

#include <algorithm>
#include <clang/AST/Decl.h>
#include <clang/AST/PrettyPrinter.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/Support/Casting.h>
#include <optional>

/**
 * @file HavocPolicy.cpp
 * @brief Implements @ref planPointer and @ref renderPointerStorage; every helper is file-local.
 *
 * Planning: @c classifyPointee picks the storage shape for a pointee, @c collectFields
 * walks a record for the pointers inside it, and @c addField plans each of those one
 * level deeper. Any rejection (past the depth bound, unspellable, unassignable)
 * propagates up and makes the whole plan non-viable. A pointer back to a record being walked
 * (a list's @c next) is a self-reference: it gets a node that restarts that record's depth,
 * up to @c recursionDepth nodes along the chain, and is NULL past them.
 *
 * Rendering: @c renderStorage declares a plan's storage, fills it (field by field
 * when the plan is fieldwise, else one @c __VERIFIER_nondet_memory), then
 * recursively declares each field's storage and assigns the field to it.
 */

namespace {

/**
 * @brief The file-scope declaration a cast to @p pointee needs, or "" if none.
 */
std::string pointeeFwdDecl(clang::QualType pointee, const clang::SourceManager &mgr) {
  const clang::TagDecl *tag = pointee->getAsTagDecl();
  if (!tag) return "";
  std::string kind(tag->getKindName());
  if (const auto *typedefType = pointee->getAs<clang::TypedefType>()) {
    const clang::TypedefNameDecl *decl = typedefType->getDecl();
    if (decl && !mgr.isInMainFile(decl->getLocation()) &&
        !mgr.isInSystemHeader(mgr.getFileLoc(decl->getLocation()))) {
      std::string name = decl->getName().str();
      std::string synth = tag->getName().empty() ? "__havoc_" + name : tag->getName().str();
      return "typedef " + kind + " " + synth + " " + name;
    }
    return "";
  }
  if (tag->getName().empty()) return "";
  return kind + " " + tag->getName().str();
}

/**
 * @brief True if @c sizeof(pointee) is usable in the output: complete, and a
 * tag's definition lives in the main file rather than a stripped header, or in a
 * project header when @p localHeadersInlined (the filter, ahead of the header closure).
 */
bool isSizedPointee(clang::QualType pointee, const clang::SourceManager &mgr,
                    bool localHeadersInlined) {
  if (pointee->isVoidType() || pointee->isIncompleteType()) return false;
  if (const clang::TagDecl *tag = pointee->getAsTagDecl()) {
    const clang::TagDecl *def = tag->getDefinition();
    if (!def) return false;
    if (mgr.isInMainFile(def->getLocation())) return true;
    return localHeadersInlined && !mgr.isInSystemHeader(mgr.getFileLoc(def->getLocation()));
  }
  return true;
}

/**
 * @brief False if @p type bottoms out in an anonymous tag with no typedef, or in a
 * compiler-internal tag (va_list's `__va_list_tag`), which has no spelling for a
 * storage declaration or cast.
 */
bool isSpellable(clang::QualType type) {
  clang::QualType base = type.getCanonicalType();
  while (base->isAnyPointerType() || base->isArrayType())
    base = base->isAnyPointerType() ? base->getPointeeType()
                                    : base->getAsArrayTypeUnsafe()->getElementType();
  if (const clang::TagDecl *tag = base->getAsTagDecl(); tag && tag->isImplicit()) return false;
  while (!type->getAs<clang::TypedefType>()) {
    if (type->isAnyPointerType()) type = type->getPointeeType();
    else if (const clang::ArrayType *array = type->getAsArrayTypeUnsafe())
      type = array->getElementType();
    else {
      const clang::TagDecl *tag = type->getAsTagDecl();
      return !tag || !tag->getName().empty();
    }
  }
  return true;
}

/// State of one @ref planPointer walk.
struct Walk {
  const clang::SourceManager &mgr;
  const HavocBounds &havoc;
  /// Records whose elements are being planned, outermost first, with the depth each started at.
  std::vector<std::pair<const clang::RecordDecl *, unsigned>> nodes;
  unsigned nodesLeft = 0; ///< Nodes still allowed along the current self-reference chain.
  bool localHeadersInlined = false;
};

bool classifyPointee(clang::QualType pointee, Walk &walk, unsigned depth, PointerPlan &plan);

/// The entry in @c walk.nodes for the record @p type points to, or null if it is not being walked.
const std::pair<const clang::RecordDecl *, unsigned> *selfReference(clang::QualType type,
                                                                    const Walk &walk) {
  const clang::RecordDecl *record = type->getPointeeType()->getAsRecordDecl();
  const clang::RecordDecl *def = record ? record->getDefinition() : nullptr;
  if (!def) return nullptr;
  for (const auto &node : walk.nodes)
    if (node.first == def) return &node;
  return nullptr;
}

/**
 * @brief Plans the pointer of @p type at @p path in each element of @p parent
 * and appends it to @c parent.fields.
 *
 * @param depth Levels remaining for @p parent.
 * @return False if it can't be given storage: a function pointer, an
 * unspellable pointee, past the depth bound, or a self-reference with recursion off.
 */
bool addField(PointerPlan &parent, std::vector<const clang::FieldDecl *> path, clang::QualType type,
              Walk &walk, unsigned depth) {
  if (type->isFunctionPointerType() || !isSpellable(type)) return false;
  PointerPlan field;
  field.type = type;
  field.path = std::move(path);
  field.shape = PointerShape::Block;
  field.viable = true;
  if (const auto *node = selfReference(type, walk)) {
    if (walk.havoc.recursionDepth == 0) return false;
    if (walk.nodesLeft == 0) {
      field.null = true; // the end of the chain, as a real list's last next is
    } else {
      --walk.nodesLeft;
      if (walk.havoc.recursiveSingleNode) field.elems = 1;
      bool planned = classifyPointee(type->getPointeeType(), walk, node->second, field);
      ++walk.nodesLeft;
      if (!planned) return false;
    }
    parent.fields.push_back(std::move(field));
    return true;
  }
  if (depth == 1 || !classifyPointee(type->getPointeeType(), walk, depth - 1, field)) return false;
  parent.fields.push_back(std::move(field));
  return true;
}

} // namespace

bool holdsPointer(clang::QualType type, unsigned depth) {
  while (const clang::ArrayType *array = type->getAsArrayTypeUnsafe())
    type = array->getElementType();
  if (type->isAnyPointerType()) return true;
  const clang::RecordDecl *record = type->getAsRecordDecl();
  const clang::RecordDecl *def = record ? record->getDefinition() : nullptr;
  if (!def) return false;
  if (depth > 8) return true; // too deep to rule a pointer out
  for (const clang::FieldDecl *field : def->fields())
    if (holdsPointer(field->getType(), depth + 1)) return true;
  return false;
}

namespace {

/**
 * @brief The nondet suffix a storage element or record field of @p type is
 * assigned from, or nullopt if it must be filled with @c __VERIFIER_nondet_memory.
 */
std::optional<std::string> scalarFieldSuffix(clang::QualType type, bool readOnly) {
  if (readOnly) return std::nullopt; // only nondet_memory can write a const member
  return verifierSuffixForType(type);
}

/**
 * @brief Adds a @c __VERIFIER_nondet_memory fill of the member at @p path to
 * @c plan.fieldwiseFill.
 *
 * An anonymous member has no name to address, so its fill covers the record
 * enclosing it and goes ahead of that record's other fills, which overwrite it.
 */
void addMemoryFill(PointerPlan &plan, std::vector<const clang::FieldDecl *> path) {
  std::vector<FieldFill> &fills = *plan.fieldwiseFill;
  if (path.empty() || !path.back()->isAnonymousStructOrUnion()) {
    fills.push_back({std::move(path), std::nullopt});
    return;
  }
  while (!path.empty() && path.back()->isAnonymousStructOrUnion())
    path.pop_back();
  // The enclosing record is still being walked, so its fills run from here to the end.
  auto first = std::find_if(fills.begin(), fills.end(), [&](const FieldFill &fill) {
    return fill.path.size() >= path.size() &&
           std::equal(path.begin(), path.end(), fill.path.begin());
  });
  if (first != fills.end() && first->path == path && !first->suffix) return; // already filled whole
  fills.insert(first, {std::move(path), std::nullopt});
}

/**
 * @brief Appends a field for every pointer reachable by value inside @p record,
 * and a fill for every other member to @c plan.fieldwiseFill. A member with no
 * typed nondet gets a @c __VERIFIER_nondet_memory fill.
 *
 * @param readOnly The record is reached through a const member.
 * @param enclosing Records being walked above this one.
 * @return False if the record has a flexible array member, a pointer can't be
 * assigned (a const member or a union member), or @ref addField rejects it.
 */
bool collectFields(const clang::RecordDecl *record,
                   const std::vector<const clang::FieldDecl *> &path, bool readOnly, Walk &walk,
                   unsigned depth, PointerPlan &plan,
                   std::vector<const clang::RecordDecl *> enclosing = {}) {
  const clang::RecordDecl *def = record->getDefinition();
  if (!def || def->isUnion()) { // assigning one member would clobber its siblings
    if (def)
      for (const clang::FieldDecl *field : def->fields())
        if (holdsPointer(field->getType())) return false; // a member pointer is never initialized
    addMemoryFill(plan, path);
    return true;
  }
  if (def->hasFlexibleArrayMember())
    return false; // the tail is outside sizeof, so outside every element
  // Error recovery can leave a record containing itself by value.
  if (std::find(enclosing.begin(), enclosing.end(), def) != enclosing.end()) {
    addMemoryFill(plan, path);
    return true;
  }
  enclosing.push_back(def);
  bool fillWhole = false;
  for (const clang::FieldDecl *field : def->fields()) {
    if (field->isInvalidDecl() || field->isUnnamedBitField()) continue; // padding, not addressable
    std::vector<const clang::FieldDecl *> fieldPath = path;
    fieldPath.push_back(field);
    clang::QualType type = field->getType();
    while (const auto *array =
               llvm::dyn_cast_or_null<clang::ConstantArrayType>(type->getAsArrayTypeUnsafe()))
      type = array->getElementType();
    bool fieldReadOnly = readOnly || type.isConstQualified();
    if (type->isAnyPointerType()) {
      if (fieldReadOnly || !addField(plan, fieldPath, type, walk, depth)) return false;
    } else if (const clang::RecordDecl *nested = type->getAsRecordDecl()) {
      if (!collectFields(nested, fieldPath, fieldReadOnly, walk, depth, plan, enclosing))
        return false;
    } else {
      std::optional<std::string> suffix = scalarFieldSuffix(type, fieldReadOnly);
      if (!suffix && field->isBitField()) fillWhole = true;
      else
        plan.fieldwiseFill->push_back({std::move(fieldPath), std::move(suffix)});
    }
  }
  if (fillWhole) { // the whole-record fill covers every fill already collected inside it
    std::erase_if(*plan.fieldwiseFill, [&](const FieldFill &fill) {
      return fill.path.size() >= path.size() &&
             std::equal(path.begin(), path.end(), fill.path.begin());
    });
    addMemoryFill(plan, path);
  }
  return true;
}

/**
 * @brief Classifies storage for elements of @p pointee into @p plan, planning
 * the pointers inside each element @p depth - 1 levels further.
 *
 * @param depth Levels remaining, including this storage; at least 1.
 * @return False if no storage can be built, including when an element holds a
 * pointer past the depth bound.
 */
bool classifyPointee(clang::QualType pointee, Walk &walk, unsigned depth, PointerPlan &plan) {
  const clang::SourceManager &mgr = walk.mgr;
  if (pointee->isAnyCharacterType()) {
    plan.shape = PointerShape::CString;
    return true;
  }
  if (pointee->isAnyPointerType()) { // storage is unqualified, so a const element still assigns
    plan.fieldwiseFill.emplace();
    return addField(plan, {}, pointee, walk, depth);
  }
  if (!isSizedPointee(pointee, mgr, walk.localHeadersInlined)) {
    plan.shape = PointerShape::Opaque;
    plan.fwdDecl = pointeeFwdDecl(pointee, mgr);
    return true;
  }
  if (const clang::RecordDecl *record = pointee->getAsRecordDecl()) {
    if (plan.shape != PointerShape::Array) plan.shape = PointerShape::Record;
    plan.fieldwiseFill.emplace();
    walk.nodes.push_back({record->getDefinition(), depth});
    bool collected = collectFields(record, {}, false, walk, depth, plan);
    walk.nodes.pop_back();
    return collected;
  }
  plan.fieldwiseFill.emplace().push_back({{}, scalarFieldSuffix(pointee, false)});
  return true;
}

/**
 * @brief Drops the fieldwise fill from @p plan and every plan beneath it.
 */
void useBulkFill(PointerPlan &plan) {
  plan.fieldwiseFill.reset();
  for (PointerPlan &field : plan.fields)
    useBulkFill(field);
}

/**
 * @brief Sets @c nullSlot on @p plan and every plan beneath it whose elements are pointers.
 */
void addNullSlots(PointerPlan &plan) {
  plan.nullSlot = std::any_of(plan.fields.begin(), plan.fields.end(),
                              [](const PointerPlan &field) { return field.path.empty(); });
  for (PointerPlan &field : plan.fields)
    addNullSlots(field);
}

std::string elementCount(const PointerPlan &plan) {
  return storageElementCount(plan, HavocBounds{}).spelling(); // spelling ignores the bounds
}

std::string loopVar(size_t i) { return "__i" + std::to_string(i); }

std::string indexed(const std::string &name, size_t count) {
  std::string out = name;
  for (size_t i = 0; i < count; ++i)
    out += "[" + loopVar(i) + "]";
  return out;
}

/**
 * @brief The type of one element of @p plan's storage; null if @c plan.type is
 * neither a pointer nor a constant array.
 */
clang::QualType elementType(const PointerPlan &plan) {
  if (plan.type.isNull()) return {};
  if (const auto *array =
          llvm::dyn_cast_or_null<clang::ConstantArrayType>(plan.type->getAsArrayTypeUnsafe()))
    return array->getElementType();
  return plan.type->getPointeeType();
}

/**
 * @brief Appends the access to @p path within one element to @p lhs, and a loop
 * bound to @p dims for every array along it.
 */
void appendMemberAccess(const std::vector<const clang::FieldDecl *> &path, std::string &lhs,
                        std::vector<std::string> &dims) {
  for (const clang::FieldDecl *member : path) {
    if (!member->isAnonymousStructOrUnion()) lhs += "." + member->getName().str();
    clang::QualType type = member->getType();
    while (const auto *array =
               llvm::dyn_cast_or_null<clang::ConstantArrayType>(type->getAsArrayTypeUnsafe())) {
      lhs += "[" + loopVar(dims.size()) + "]";
      dims.push_back(std::to_string(array->getSize().getZExtValue()));
      type = array->getElementType();
    }
  }
}

/**
 * @brief Emits loops over @p dims then @p stmt innermost.
 *
 * @param looped Leading entries of @p dims the caller has already opened loops for.
 */
void emitLooped(const std::string &stmt, const std::vector<std::string> &dims,
                const std::string &indent, std::string &out, size_t looped = 0) {
  for (size_t i = looped; i < dims.size(); ++i)
    out += indent + std::string(2 * i, ' ') + "for (int " + loopVar(i) + " = 0; " + loopVar(i) +
           " < " + dims[i] + "; ++" + loopVar(i) + ")\n";
  out += indent + std::string(2 * dims.size(), ' ') + stmt + ";\n";
}

/**
 * @brief Fills every element of @p name per @p fills in one loop nest over
 * @p dims, or with one bulk fill of @p bytes if no fill has a typed nondet.
 */
void fillFieldwise(const std::vector<FieldFill> &fills, const std::string &name,
                   const std::string &bytes, const std::vector<std::string> &dims,
                   const std::string &indent, std::string &out) {
  if (fills.empty()) return;
  if (std::none_of(fills.begin(), fills.end(), [](const FieldFill &f) { return f.suffix; })) {
    out += indent + "__VERIFIER_nondet_memory(" + name + ", " + bytes + ");\n";
    return;
  }
  const char *open = fills.size() > 1 ? " {\n" : "\n";
  for (size_t i = 0; i < dims.size(); ++i)
    out += indent + std::string(2 * i, ' ') + "for (int " + loopVar(i) + " = 0; " + loopVar(i) +
           " < " + dims[i] + "; ++" + loopVar(i) + ")" + open;
  for (const FieldFill &fill : fills) {
    std::string lhs = indexed(name, dims.size());
    std::vector<std::string> loopDims = dims;
    appendMemberAccess(fill.path, lhs, loopDims);
    std::string stmt =
        fill.suffix
            ? lhs + " = __VERIFIER_nondet_" + *fill.suffix + "()"
            // the cast drops a const member's qualifier, which nondet_memory's void * can't take
            : "__VERIFIER_nondet_memory((void *)&" + lhs + ", sizeof(" + lhs + "))";
    emitLooped(stmt, loopDims, indent, out, dims.size());
  }
  if (fills.size() == 1) return;
  for (size_t i = dims.size(); i-- > 0;)
    out += indent + std::string(2 * i, ' ') + "}\n";
}

/**
 * @brief Emits @c name[outer...][count] storage for @p plan, fills it (field by
 * field when @c plan.fieldwiseFill is set, else in bulk), and assigns every
 * pointer field in every element, recursing into fields first.
 *
 * @param kind @c Heap declares @c name as a pointer to @c malloc'd storage; @p outer must be empty.
 */
void renderStorage(const PointerPlan &plan, const std::string &name,
                   const std::vector<std::string> &outer, const std::string &indent,
                   std::string &out, StorageKind kind = StorageKind::Stack) {
  bool heap = kind == StorageKind::Heap;
  std::string count = elementCount(plan);
  std::string allocated = plan.nullSlot ? count + " + 1" : count;
  std::string element = plan.shape == PointerShape::Opaque
                            ? "unsigned char" // alignment potentially an issue
                            : elementType(plan).getUnqualifiedType().getAsString();
  std::string bytes =
      heap ? "sizeof(" + element + ") * " + (plan.nullSlot ? "(" + allocated + ")" : count)
           : "sizeof(" + name + ")";
  std::string decl = heap ? "*" + name : name;
  for (const std::string &dim : outer)
    decl += "[" + dim + "]";
  if (!heap) decl += "[" + allocated + "]";
  if (plan.shape == PointerShape::Opaque) decl = "unsigned char " + decl;
  else // appends an n-dimensional element's own bounds after ours
    elementType(plan).getUnqualifiedType().getAsStringInternal(decl, clang::LangOptions());
  if (heap) decl += " = malloc(" + bytes + ")";
  else if (kind == StorageKind::Static)
    decl = "static " + decl;
  out += indent + decl + ";\n";
  if (plan.shape == PointerShape::CString) return; // filled where it is referenced

  std::vector<std::string> dims = outer;
  dims.push_back(count);
  if (plan.fieldwiseFill) fillFieldwise(*plan.fieldwiseFill, name, bytes, dims, indent, out);
  else
    out += indent + "__VERIFIER_nondet_memory(" + name + ", " + bytes + ");\n";
  for (size_t f = 0; f < plan.fields.size(); ++f) {
    const PointerPlan &field = plan.fields[f];
    std::vector<std::string> loopDims = dims;
    std::string lhs = indexed(name, dims.size());
    appendMemberAccess(field.path, lhs, loopDims);
    if (field.null) {
      emitLooped(lhs + " = 0", loopDims, indent, out);
      continue;
    }

    std::string storage = name + "_" + std::to_string(f);
    renderStorage(field, storage, loopDims, indent, out,
                  kind == StorageKind::Stack ? StorageKind::Stack : StorageKind::Static);
    std::string value = indexed(storage, loopDims.size());
    if (field.shape == PointerShape::CString)
      value = "__havoc_cstring_fill(" + value + ", __HAVOC_STR_MAX)";
    else if (field.shape == PointerShape::Opaque)
      value = "(" + field.type.getAsString() + ")" + value;
    emitLooped(lhs + " = " + value, loopDims, indent, out);
  }
  if (plan.nullSlot)
    emitLooped(indexed(name, outer.size()) + "[" + count + "] = 0", outer, indent, out);
}

} // namespace

PointerPlan planPointer(clang::QualType QT, const clang::SourceManager &mgr,
                        const HavocBounds &havoc, bool localHeadersInlined) {
  PointerPlan plan;
  if (QT.isNull() || QT.getTypePtrOrNull() == nullptr) return plan;
  plan.type = QT;

  clang::QualType pointee;
  if (const auto *arrayType =
          llvm::dyn_cast_or_null<clang::ConstantArrayType>(QT->getAsArrayTypeUnsafe())) {
    pointee = arrayType->getElementType();
    plan.shape = PointerShape::Array;
  } else if (QT->isAnyPointerType()) {
    pointee = QT->getPointeeType();
    plan.shape = PointerShape::Block;
  } else {
    return plan; // not a pointer at all
  }

  if (QT->isFunctionPointerType() || pointee->isFunctionType()) {
    plan.shape = PointerShape::Function;
    return plan;
  }
  if (!isSpellable(QT)) return plan; // no name for the storage or the cast

  if (havoc.pointerDepth == 0) { // typed storage, bulk-filled: pointers inside stay nondet bytes
    if (pointee->isAnyCharacterType()) {
      plan.shape = PointerShape::CString;
    } else if (!isSizedPointee(pointee, mgr, localHeadersInlined)) {
      plan.shape = PointerShape::Opaque;
      plan.fwdDecl = pointeeFwdDecl(pointee, mgr);
    } else if (const clang::RecordDecl *record = pointee->getAsRecordDecl()) {
      if (record->getDefinition()->hasFlexibleArrayMember())
        return plan; // the tail is outside every element
      if (plan.shape != PointerShape::Array) plan.shape = PointerShape::Record;
    }
    plan.viable = true;
    return plan;
  }

  Walk walk{
      mgr, havoc, {}, havoc.recursionDepth > 0 ? havoc.recursionDepth - 1 : 0, localHeadersInlined};
  plan.viable = classifyPointee(pointee, walk, havoc.pointerDepth, plan);
  if (!havoc.fieldwise) useBulkFill(plan); // viability is unaffected; only the fill changes
  if (havoc.nullTerminatePointerArrays) addNullSlots(plan);
  return plan;
}

PointerStorage renderPointerStorage(const PointerPlan &plan, const std::string &name,
                                    const std::string &castType, const std::string &indent,
                                    StorageKind kind) {
  PointerStorage out;
  if (!plan.viable) return out;
  if (plan.shape != PointerShape::Opaque && elementType(plan).isNull()) return out;

  renderStorage(plan, name, {}, indent, out.decls, kind);
  if (plan.shape == PointerShape::CString) {
    out.arg = "__havoc_cstring_fill(" + name + ", " + elementCount(plan) + ")";
  } else if (plan.shape == PointerShape::Opaque) {
    out.arg = castType.empty() ? name : "(" + castType + ")" + name;
  } else {
    out.arg = name;
  }
  return out;
}

std::optional<uint64_t> fixedElementCount(const PointerPlan &plan) {
  if (plan.elems) return plan.elems;
  if (plan.shape != PointerShape::Array) return std::nullopt;
  return llvm::cast<clang::ConstantArrayType>(plan.type->getAsArrayTypeUnsafe())
      ->getSize()
      .getZExtValue();
}

ElementCount storageElementCount(const PointerPlan &plan, const HavocBounds &havoc) {
  if (std::optional<uint64_t> fixed = fixedElementCount(plan)) return {*fixed, ""};
  switch (plan.shape) {
  case PointerShape::CString:
    return {static_cast<uint64_t>(havoc.strMax), "__HAVOC_STR_MAX"};
  case PointerShape::Opaque:
    return {static_cast<uint64_t>(havoc.blockMax), "__HAVOC_BLOCK_MAX"};
  default:
    return {static_cast<uint64_t>(havoc.arrayElems), "__HAVOC_ARRAY_ELEMS"};
  }
}
