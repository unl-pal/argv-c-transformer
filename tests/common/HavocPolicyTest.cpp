// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "HavocPolicy.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <gtest/gtest.h>
#include <memory>
#include <string>

// ---------------------------------------------------------------------------
// planPointer is pure AST -> decision, so these tests need no Rewriter and no
// frontend action: parse a declaration, hand the classifier the parameter's
// type, and inspect the plan. Note getOriginalType() rather than getType():
// the pre-decay type is what preserves `T[N]`'s declared bound, and it is what
// both production call sites use.
// ---------------------------------------------------------------------------

namespace {

struct Parsed {
  std::unique_ptr<clang::ASTUnit> ast;
  PointerPlan plan;
};

// Parses `code`, finds the first parameter of the function named `func`, and
// classifies its declared (pre-decay) type. The ASTUnit is returned alongside
// the plan because the plan's strings outlive nothing but the AST must stay
// alive for the duration of the parse itself.
Parsed planFirstParamWith(const std::string &code, const HavocBounds &havoc,
                          const std::string &func = "f") {
  Parsed p;
  p.ast = clang::tooling::buildASTFromCodeWithArgs(code, {"-xc"}, "test.c");
  EXPECT_NE(p.ast, nullptr) << "AST failed to build for:\n" << code;
  if (!p.ast) return p;

  clang::ASTContext &ctx = p.ast->getASTContext();
  for (clang::Decl *decl : ctx.getTranslationUnitDecl()->decls()) {
    auto *fn = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!fn || fn->getNameAsString() != func || fn->param_empty()) continue;
    p.plan = planPointer(fn->getParamDecl(0)->getOriginalType(), ctx.getSourceManager(), havoc);
    return p;
  }
  ADD_FAILURE() << "no function named " << func << " with a parameter";
  return p;
}

Parsed planFirstParam(const std::string &code, unsigned depth = 1, const std::string &func = "f",
                      bool nullSlots = true) {
  HavocBounds havoc;
  havoc.pointerDepth = depth;
  havoc.nullTerminatePointerArrays = nullSlots;
  return planFirstParamWith(code, havoc, func);
}

// The storage declaration renderPointerStorage emits for a plan, without indent.
std::string storageDecl(const PointerPlan &plan) {
  std::string decls = renderPointerStorage(plan, "__h0", "", "").decls;
  return decls.substr(0, decls.find('\n'));
}

std::vector<std::string> memberNames(const PointerPlan &field) {
  std::vector<std::string> names;
  for (const clang::FieldDecl *member : field.path)
    names.push_back(member->getName().str());
  return names;
}

} // namespace

// ---------------------------------------------------------------------------
// Viable shapes
// ---------------------------------------------------------------------------

TEST(PlanPointer, ConstCharPointerIsStillCString) {
  // Qualifiers on the pointee must not defeat the char check.
  auto p = planFirstParam("void f(const char *s) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::CString);
}

TEST(PlanPointer, ScalarPointerIsBlockSizedByPointee) {
  // No declared bound, so the block is kArrayElems of them - sized by the
  // real pointee type rather than a fixed byte count.
  auto p = planFirstParam("void f(int *a) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Block);
}

TEST(PlanPointer, ArrayParamKeepsDeclaredBound) {
  // `int a[3]` decays to `int *` in getType(), but getOriginalType() still
  // carries the ConstantArrayType, so the exact bound is recoverable.
  auto p = planFirstParam("void f(int a[3]) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Array);
  EXPECT_EQ(storageDecl(p.plan), "int __h0[3];");
}

TEST(PlanPointer, VoidPointerIsOpaqueByteCount) {
  auto p = planFirstParam("void f(void *p) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Opaque);
}

TEST(PlanPointer, IncompleteRecordPointerIsOpaque) {
  // Only a forward declaration is visible, so sizeof() is unavailable; the
  // flat byte block is the only safe sizing.
  auto p = planFirstParam("struct Hidden; void f(struct Hidden *p) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Opaque);
}

TEST(PlanPointer, IncompleteEnumPointerIsOpaqueWithTag) {
  // An enum is a tag too: an incomplete one is opaque, and its cast needs the
  // tag hoisted just like a struct's, or the harness names a fresh enum type.
  auto p = planFirstParam("enum Color; void f(enum Color *c) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Opaque);
  EXPECT_EQ(p.plan.fwdDecl, "enum Color");
}

TEST(PlanPointer, PointerFreeRecordIsSizedByType) {
  auto p = planFirstParam("struct Point { int x; int y; };\n"
                          "void f(struct Point *p) {}");
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Record);
}

// ---------------------------------------------------------------------------
// Recursive initialization: pointers inside the storage become slots, given
// their own storage while the depth lasts; one past it makes the plan non-viable.
// ---------------------------------------------------------------------------

TEST(PlanPointer, PointerToPointerIsDroppedAtDepthOne) {
  auto p = planFirstParam("void f(char **argv) {}");
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, PointerToPointerGetsStringsAtDepthTwo) {
  auto p = planFirstParam("void f(char **argv) {}", 2);
  EXPECT_TRUE(p.plan.viable);
  ASSERT_EQ(p.plan.fields.size(), 1u);
  EXPECT_EQ(p.plan.fields[0].shape, PointerShape::CString);
}

TEST(PlanPointer, RecordWithPointerFieldIsDroppedAtDepthOne) {
  auto p = planFirstParam("struct Box { int v; int *data; };\n"
                          "void f(struct Box *b) {}");
  EXPECT_FALSE(p.plan.viable);
}

// ---------------------------------------------------------------------------
// Self-references: a chain of havocRecursionDepth nodes, then NULL.
// ---------------------------------------------------------------------------

const char *kList = "struct Node { int v; char *name; struct Node *next; };\n"
                    "void f(struct Node *n) {}";

// The plan for the self-reference inside @p plan's elements, or null if there is none.
const PointerPlan *nextOf(const PointerPlan &plan) {
  for (const PointerPlan &field : plan.fields)
    if (!field.path.empty() && field.path.back()->getName() == "next") return &field;
  return nullptr;
}

TEST(PlanPointer, SelfReferenceIsAChainEndingInNull) {
  HavocBounds havoc;
  havoc.recursionDepth = 3;
  auto p = planFirstParamWith(kList, havoc);
  ASSERT_TRUE(p.plan.viable);
  const PointerPlan *second = nextOf(p.plan);
  ASSERT_NE(second, nullptr);
  EXPECT_FALSE(second->null);
  EXPECT_EQ(second->elems, std::optional<uint64_t>(1));
  EXPECT_EQ(second->fields.size(), 2u); // each node gets its own name, at the record's depth
  const PointerPlan *third = nextOf(*second);
  ASSERT_NE(third, nullptr);
  EXPECT_FALSE(third->null);
  const PointerPlan *end = nextOf(*third);
  ASSERT_NE(end, nullptr);
  EXPECT_TRUE(end->null);
  EXPECT_TRUE(end->fields.empty());
}

TEST(PlanPointer, RecursiveNodesCanUseFullArrays) {
  HavocBounds havoc;
  havoc.recursiveSingleNode = false;
  auto p = planFirstParamWith(kList, havoc);
  ASSERT_TRUE(p.plan.viable);
  ASSERT_NE(nextOf(p.plan), nullptr);
  EXPECT_FALSE(nextOf(p.plan)->elems.has_value()); // __HAVOC_ARRAY_ELEMS
}

TEST(PlanPointer, ProjectHeaderRecordIsJudgedAsIfInlined) {
  // Opaque while its definition is in a header; walked, and non-viable for its function-pointer
  // field, once the filter plans it as the header closure will place it.
  auto ast = clang::tooling::buildASTFromCodeWithArgs(
      "#include \"rec.h\"\nvoid f(struct R *r) {}", {"-xc"}, "test.c", "clang-tool",
      std::make_shared<clang::PCHContainerOperations>(),
      clang::tooling::getClangStripDependencyFileAdjuster(),
      {{"rec.h", "struct R { int (*fn)(void); };"}});
  ASSERT_NE(ast, nullptr);
  clang::ASTContext &ctx = ast->getASTContext();
  const clang::FunctionDecl *f = nullptr;
  for (clang::Decl *decl : ctx.getTranslationUnitDecl()->decls())
    if (auto *fn = llvm::dyn_cast<clang::FunctionDecl>(decl)) f = fn;
  ASSERT_NE(f, nullptr);
  clang::QualType type = f->getParamDecl(0)->getOriginalType();
  EXPECT_TRUE(planPointer(type, ctx.getSourceManager(), HavocBounds{}).viable);
  EXPECT_FALSE(planPointer(type, ctx.getSourceManager(), HavocBounds{}, true).viable);
}

TEST(PlanPointer, EachChildOfATreeIsItsOwnChain) {
  auto p = planFirstParamWith("struct T { struct T *left, *right; };\n"
                              "void f(struct T *t) {}",
                              HavocBounds{});
  ASSERT_TRUE(p.plan.viable);
  ASSERT_EQ(p.plan.fields.size(), 2u);
  for (const PointerPlan &child : p.plan.fields)
    EXPECT_EQ(child.fields.size(), 2u); // both grandchildren too, not one shared budget
}

TEST(PlanPointer, RecursionDepthZeroLeavesSelfReferenceUnviable) {
  HavocBounds havoc;
  havoc.recursionDepth = 0;
  EXPECT_FALSE(planFirstParamWith(kList, havoc).plan.viable);
}

TEST(PlanPointer, MutualRecursionIsASelfReference) {
  auto p = planFirstParamWith("struct A;\n"
                              "struct B { struct A *back; };\n"
                              "struct A { int y; struct B *fwd; };\n"
                              "void f(struct A *a) {}",
                              HavocBounds{});
  EXPECT_TRUE(p.plan.viable);
}

TEST(PlanPointer, NestedRecordFieldPathsThroughTheMember) {
  auto p = planFirstParam("struct Inner { char *name; };\n"
                          "struct Outer { int id; struct Inner inner; };\n"
                          "void f(struct Outer *o) {}",
                          2);
  EXPECT_TRUE(p.plan.viable);
  ASSERT_EQ(p.plan.fields.size(), 1u);
  EXPECT_EQ(memberNames(p.plan.fields[0]), (std::vector<std::string>{"inner", "name"}));
  EXPECT_EQ(p.plan.fields[0].shape, PointerShape::CString);
}

TEST(PlanPointer, PointerArrayFieldPathsToTheArrayMember) {
  auto p = planFirstParam("struct Names { char *names[4]; };\n"
                          "void f(struct Names *n) {}",
                          2);
  ASSERT_EQ(p.plan.fields.size(), 1u);
  EXPECT_EQ(memberNames(p.plan.fields[0]), std::vector<std::string>{"names"});
}

TEST(PlanPointer, FunctionPointerFieldIsNotViable) {
  // Nothing callable can be synthesized for it.
  auto p = planFirstParam("struct Ops { int (*cb)(int); };\n"
                          "void f(struct Ops *o) {}",
                          3);
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, ArrayOfFunctionPointersIsNotViable) {
  auto p = planFirstParam("void f(int (*fs[2])(int)) {}", 2);
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, SelfContainingRecordFromErrorRecoveryTerminates) {
  // Typo correction resolves the undeclared GtkWindow to YuiWindow, so the record contains
  // itself by value.
  auto ast = clang::tooling::buildASTFromCodeWithArgs(
      "typedef struct _YuiWindow YuiWindow;\n"
      "struct _YuiWindow { GtkWindow hbox; char *name; };\n"
      "void f(YuiWindow *w) {}",
      {"-xc", "-Wno-everything"}, "test.c");
  ASSERT_NE(ast, nullptr);
  for (clang::Decl *decl : ast->getASTContext().getTranslationUnitDecl()->decls()) {
    auto *fn = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!fn || fn->getNameAsString() != "f") continue;
    HavocBounds havoc;
    havoc.pointerDepth = 2;
    planPointer(fn->getParamDecl(0)->getOriginalType(), ast->getASTContext().getSourceManager(),
                havoc);
    return; // reaching here at all is the assertion
  }
  ADD_FAILURE() << "no f";
}

TEST(PlanPointer, ConstPointerFieldIsNotViable) {
  // Can't be assigned after the fill, so it would stay a raw nondet pointer.
  auto p = planFirstParam("struct R { char *const name; };\n"
                          "void f(struct R *r) {}");
  EXPECT_FALSE(p.plan.viable);
}

// ---------------------------------------------------------------------------
// Depth 0: typed storage with no structure modelled; pointers inside stay nondet bytes.
// ---------------------------------------------------------------------------

TEST(PlanPointerDepthZero, CharPointerStaysCString) {
  auto p = planFirstParam("void f(char *s) {}", 0);
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::CString);
  EXPECT_EQ(storageDecl(p.plan), "char __h0[__HAVOC_STR_MAX];");
}

TEST(PlanPointerDepthZero, RecordWithPointersIsBulkFilledTypedStorage) {
  auto p = planFirstParam("struct Node { int v; struct Node *next; };\n"
                          "void f(struct Node *n) {}",
                          0);
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Record);
  EXPECT_TRUE(p.plan.fields.empty());
  EXPECT_FALSE(p.plan.fieldwiseFill);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct Node *");
  EXPECT_EQ(s.decls, "  struct Node __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  __VERIFIER_nondet_memory(__h0, sizeof(__h0));\n");
  EXPECT_EQ(s.arg, "__h0");
}

TEST(PlanPointerDepthZero, PointerToPointerIsTypedBlock) {
  auto p = planFirstParam("void f(char **argv) {}", 0);
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Block);
  EXPECT_TRUE(p.plan.fields.empty());
  EXPECT_EQ(storageDecl(p.plan), "char *__h0[__HAVOC_ARRAY_ELEMS];");
}

TEST(PlanPointerDepthZero, ScalarPointeeIsBulkFilled) {
  auto p = planFirstParam("void f(int *a) {}", 0);
  EXPECT_FALSE(p.plan.fieldwiseFill);
  EXPECT_EQ(storageDecl(p.plan), "int __h0[__HAVOC_ARRAY_ELEMS];");
}

TEST(PlanPointerDepthZero, ArrayOfFunctionPointersNestsTheDeclarator) {
  // The bound nests inside the declarator; appending it would name a function returning an array.
  auto p = planFirstParam("void f(int (*fs[2])(int)) {}", 0);
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(storageDecl(p.plan), "int (*__h0[2])(int);");
}

TEST(PlanPointerDepthZero, MultiDimArrayKeepsBoundOrder) {
  auto p = planFirstParam("void f(int g[3][4]) {}", 0);
  EXPECT_EQ(storageDecl(p.plan), "int __h0[3][4];");
}

TEST(PlanPointerDepthZero, IncompleteRecordIsOpaque) {
  auto p = planFirstParam("struct Hidden; void f(struct Hidden *p) {}", 0);
  EXPECT_TRUE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Opaque);
  EXPECT_EQ(storageDecl(p.plan), "unsigned char __h0[__HAVOC_BLOCK_MAX];");
  EXPECT_EQ(p.plan.fwdDecl, "struct Hidden");
}

TEST(PlanPointerDepthZero, FlexibleArrayIsNotViable) {
  auto p = planFirstParam("struct F { int n; int tail[]; };\n"
                          "void f(struct F *p) {}",
                          0);
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, AnonymousRecordPointerIsNotViable) {
  // No spelling for the storage declaration or the harness cast, at any depth.
  for (unsigned depth : {0u, 1u, 2u}) {
    auto p = planFirstParam("void f(struct { int x; } *p) {}", depth);
    EXPECT_FALSE(p.plan.viable) << "depth " << depth;
  }
}

TEST(PlanPointer, FieldToAnonymousRecordIsNotViable) {
  // No spelling for the pointee, so the field can't be given storage.
  auto p = planFirstParam("struct Outer { int id; struct { int x; } *inner; };\n"
                          "void f(struct Outer *o) {}",
                          2);
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, TypedefedAnonymousRecordIsViable) {
  auto p = planFirstParam("typedef struct { int x; } S;\nvoid f(S *p) {}");
  EXPECT_TRUE(p.plan.viable);
}

TEST(PlanPointer, FunctionPointerIsNotViable) {
  // There is no nondet value for a function pointer that can be safely called.
  auto p = planFirstParam("void f(int (*cb)(int)) {}");
  EXPECT_FALSE(p.plan.viable);
  EXPECT_EQ(p.plan.shape, PointerShape::Function);
}

// ---------------------------------------------------------------------------
// Rendering: stack storage filled with __VERIFIER_nondet_memory, no heap.
// ---------------------------------------------------------------------------

TEST(RenderPointerStorage, BlockDeclaresTypedArrayAndPassesIt) {
  auto p = planFirstParam("void f(int *a) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "int *");
  EXPECT_EQ(s.arg, "__h0");
  EXPECT_EQ(s.decls, "  int __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    __h0[__i0] = __VERIFIER_nondet_int();\n");
}

TEST(RenderPointerStorage, ArrayUsesDeclaredBound) {
  auto p = planFirstParam("void f(int a[3]) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "int *");
  EXPECT_EQ(s.decls, "  int __h0[3];\n"
                     "  for (int __i0 = 0; __i0 < 3; ++__i0)\n"
                     "    __h0[__i0] = __VERIFIER_nondet_int();\n");
}

TEST(RenderPointerStorage, EnumElementUsesUnderlyingSuffix) {
  auto p = planFirstParam("enum E { A, B };\n"
                          "void f(enum E *e) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "enum E *");
  EXPECT_EQ(s.decls, "  enum E __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    __h0[__i0] = __VERIFIER_nondet_uint();\n");
}

TEST(RenderPointerStorage, ElementWithoutSuffixIsBulkFilled) {
  for (const char *code : {"void f(long double *x) {}", "void f(int m[3][4]) {}"}) {
    auto p = planFirstParam(code);
    PointerStorage s = renderPointerStorage(p.plan, "__h0", "");
    EXPECT_NE(s.decls.find("__VERIFIER_nondet_memory(__h0, sizeof(__h0));"), std::string::npos)
        << code;
  }
}

TEST(RenderPointerStorage, CStringPlantsInBoundsTerminator) {
  // The fill and in-bounds terminator both come from argv_c_harness.h's
  // __havoc_cstring_fill helper, which hands back the same buffer, so it
  // stands in for the call directly - only the declaration is hoisted.
  auto p = planFirstParam("void f(char *s) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "char *");
  EXPECT_EQ(s.arg, "__havoc_cstring_fill(__h0, __HAVOC_STR_MAX)");
  EXPECT_EQ(s.decls, "  char __h0[__HAVOC_STR_MAX];\n");
}

TEST(RenderPointerStorage, OpaqueUsesAlignedByteBufferAndCasts) {
  auto p = planFirstParam("void f(void *p) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "void *");
  EXPECT_EQ(s.arg, "(void *)__h0");
  EXPECT_EQ(s.decls, "  unsigned char __h0[__HAVOC_BLOCK_MAX];\n"
                     "  __VERIFIER_nondet_memory(__h0, sizeof(__h0));\n");
}

TEST(RenderPointerStorage, PointerPastTheBoundRendersNothing) {
  auto p = planFirstParam("void f(char **argv) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "char **");
  EXPECT_TRUE(s.decls.empty());
  EXPECT_TRUE(s.arg.empty());
}

// ---------------------------------------------------------------------------
// Rendering with heap = true: top-level storage is malloc'd, sized from the
// element type, since sizeof(name) would be the size of a pointer.
// ---------------------------------------------------------------------------

TEST(RenderPointerStorage, HeapBulkFillSpellsSizeFromElementType) {
  auto p = planFirstParam("void f(long double *x) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "", "", StorageKind::Heap);
  EXPECT_EQ(s.arg, "__h0");
  EXPECT_EQ(s.decls,
            "long double *__h0 = malloc(sizeof(long double) * __HAVOC_ARRAY_ELEMS);\n"
            "__VERIFIER_nondet_memory(__h0, sizeof(long double) * __HAVOC_ARRAY_ELEMS);\n");
}

TEST(RenderPointerStorage, HeapOpaqueAndCString) {
  auto opaque = planFirstParam("void f(void *p) {}");
  PointerStorage o = renderPointerStorage(opaque.plan, "__h0", "void *", "", StorageKind::Heap);
  EXPECT_EQ(o.arg, "(void *)__h0");
  EXPECT_EQ(o.decls,
            "unsigned char *__h0 = malloc(sizeof(unsigned char) * __HAVOC_BLOCK_MAX);\n"
            "__VERIFIER_nondet_memory(__h0, sizeof(unsigned char) * __HAVOC_BLOCK_MAX);\n");

  auto str = planFirstParam("void f(const char *s) {}");
  PointerStorage c = renderPointerStorage(str.plan, "__h0", "const char *", "", StorageKind::Heap);
  EXPECT_EQ(c.arg, "__havoc_cstring_fill(__h0, __HAVOC_STR_MAX)");
  EXPECT_EQ(c.decls, "char *__h0 = malloc(sizeof(char) * __HAVOC_STR_MAX);\n");
}

TEST(RenderPointerStorage, HeapMakesNestedStorageStatic) {
  auto p = planFirstParam("void f(char **argv) {}", 2);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "char **", "", StorageKind::Heap);
  EXPECT_EQ(s.decls.substr(0, s.decls.find('\n')),
            "char **__h0 = malloc(sizeof(char *) * (__HAVOC_ARRAY_ELEMS + 1));");
  EXPECT_NE(s.decls.find("static char __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];"),
            std::string::npos);
  EXPECT_EQ(s.decls.find("sizeof(__h0)"), std::string::npos);
}

TEST(RenderPointerStorage, StaticAppliesToEveryLevel) {
  auto p = planFirstParam("void f(char **argv) {}", 2);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "char **", "", StorageKind::Static);
  EXPECT_EQ(s.decls.substr(0, s.decls.find('\n')), "static char *__h0[__HAVOC_ARRAY_ELEMS + 1];");
  EXPECT_NE(s.decls.find("static char __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_STR_MAX];"),
            std::string::npos);
}

// ---------------------------------------------------------------------------
// Storage whose elements are pointers gets a NULL past the counted elements.
// ---------------------------------------------------------------------------

TEST(RenderPointerStorage, NestedPointerArrayEndsEachRowInANullSlot) {
  auto p = planFirstParam("struct cmd { int n; char **args; };\n"
                          "void f(struct cmd *c) {}",
                          3);
  ASSERT_TRUE(p.plan.viable);
  EXPECT_FALSE(p.plan.nullSlot); // its elements are records, not pointers
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct cmd *", "");
  EXPECT_NE(s.decls.find("char *__h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_ARRAY_ELEMS + 1];"),
            std::string::npos);
  EXPECT_NE(s.decls.find("for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                         "  __h0_0[__i0][__HAVOC_ARRAY_ELEMS] = 0;\n"),
            std::string::npos);
}

TEST(RenderPointerStorage, NullSlotsCanBeTurnedOff) {
  auto p = planFirstParam("void f(char **argv) {}", 2, "f", false);
  EXPECT_FALSE(p.plan.nullSlot);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "char **", "");
  EXPECT_EQ(s.decls.substr(0, s.decls.find('\n')), "char *__h0[__HAVOC_ARRAY_ELEMS];");
  EXPECT_EQ(s.decls.find("[__HAVOC_ARRAY_ELEMS] = 0;"), std::string::npos);
}

TEST(RenderPointerStorage, NestedRecordGetsARowPerElement) {
  auto p = planFirstParam("struct Leaf { int v; };\n"
                          "struct Node { int v; struct Leaf *next; };\n"
                          "void f(struct Node *n) {}",
                          2);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct Node *");
  EXPECT_EQ(s.decls, "  struct Node __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    __h0[__i0].v = __VERIFIER_nondet_int();\n"
                     "  struct Leaf __h0_0[__HAVOC_ARRAY_ELEMS][__HAVOC_ARRAY_ELEMS];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    for (int __i1 = 0; __i1 < __HAVOC_ARRAY_ELEMS; ++__i1)\n"
                     "      __h0_0[__i0][__i1].v = __VERIFIER_nondet_int();\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    __h0[__i0].next = __h0_0[__i0];\n");
}

TEST(RenderPointerStorage, NestedStringFieldIsFilledPerRow) {
  auto p = planFirstParam("struct Names { char *names[4]; };\n"
                          "void f(struct Names *n) {}",
                          2);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct Names *");
  EXPECT_EQ(s.decls, "  struct Names __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  char __h0_0[__HAVOC_ARRAY_ELEMS][4][__HAVOC_STR_MAX];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    for (int __i1 = 0; __i1 < 4; ++__i1)\n"
                     "      __h0[__i0].names[__i1] = __havoc_cstring_fill(__h0_0[__i0][__i1], "
                     "__HAVOC_STR_MAX);\n");
}

TEST(RenderPointerStorage, FieldWithoutSuffixIsMemoryFilledAlone) {
  for (const char *field : {"union { int i; float f; } u", "long double u", "const int u"}) {
    auto p = planFirstParam(std::string("struct T { int k; ") + field + "; };\n" +
                            "void f(struct T *t) {}");
    PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
    EXPECT_EQ(s.decls,
              "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
              "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {\n"
              "    __h0[__i0].k = __VERIFIER_nondet_int();\n"
              "    __VERIFIER_nondet_memory((void *)&__h0[__i0].u, sizeof(__h0[__i0].u));\n"
              "  }\n")
        << field;
  }
}

TEST(RenderPointerStorage, UnaddressableBitfieldMemoryFillsItsRecord) {
  auto p = planFirstParam("struct In { int a; const int b : 3; };\n"
                          "struct T { int k; struct In in; };\n"
                          "void f(struct T *t) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
  EXPECT_EQ(s.decls,
            "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
            "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {\n"
            "    __h0[__i0].k = __VERIFIER_nondet_int();\n"
            "    __VERIFIER_nondet_memory((void *)&__h0[__i0].in, sizeof(__h0[__i0].in));\n"
            "  }\n");
}

TEST(RenderPointerStorage, AnonymousMemberFillPrecedesItsRecordsTypedFills) {
  for (const char *member : {"union { int i; float f; }", "struct { const int ro : 3; int rw; }"}) {
    auto p = planFirstParam(std::string("struct T { int k; ") + member + "; short z; };\n" +
                            "void f(struct T *t) {}");
    PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
    EXPECT_EQ(s.decls, "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
                       "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {\n"
                       "    __VERIFIER_nondet_memory((void *)&__h0[__i0], sizeof(__h0[__i0]));\n"
                       "    __h0[__i0].k = __VERIFIER_nondet_int();\n"
                       "    __h0[__i0].z = __VERIFIER_nondet_short();\n"
                       "  }\n")
        << member;
  }
}

TEST(RenderPointerStorage, AnonymousMemberFillStaysInsideANestedRecord) {
  auto p = planFirstParam(
      "struct In { int a; union { int i; float f; }; union { char c; short s; }; };\n"
      "struct T { int k; struct In in; };\n"
      "void f(struct T *t) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
  EXPECT_EQ(s.decls,
            "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
            "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0) {\n"
            "    __h0[__i0].k = __VERIFIER_nondet_int();\n"
            "    __VERIFIER_nondet_memory((void *)&__h0[__i0].in, sizeof(__h0[__i0].in));\n"
            "    __h0[__i0].in.a = __VERIFIER_nondet_int();\n"
            "  }\n");
}

TEST(RenderPointerStorage, EnumFieldNamedThroughAForwardDeclarationIsTyped) {
  auto p = planFirstParam("enum E;\ntypedef enum E ET;\nenum E { A, B };\n"
                          "struct T { ET e; };\n"
                          "void f(struct T *t) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
  EXPECT_EQ(s.decls, "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  for (int __i0 = 0; __i0 < __HAVOC_ARRAY_ELEMS; ++__i0)\n"
                     "    __h0[__i0].e = __VERIFIER_nondet_uint();\n");
}

TEST(RenderPointerStorage, NoTypedFieldIsBulkFilled) {
  auto p = planFirstParam("struct T { long double x; const int k; };\n"
                          "void f(struct T *t) {}");
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "struct T *");
  EXPECT_EQ(s.decls, "  struct T __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  __VERIFIER_nondet_memory(__h0, sizeof(__h0));\n");
}

TEST(PlanPointer, UnionWithPointerMemberIsNeverViable) {
  auto p = planFirstParam("union Cell { int i; char *s; };\n"
                          "void f(union Cell *c) {}",
                          3);
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, UnionWithoutPointersIsBulkFilled) {
  auto p = planFirstParam("union Num { int i; float f; };\n"
                          "void f(union Num *n) {}");
  EXPECT_TRUE(p.plan.viable);
  PointerStorage s = renderPointerStorage(p.plan, "__h0", "union Num *");
  EXPECT_EQ(s.decls, "  union Num __h0[__HAVOC_ARRAY_ELEMS];\n"
                     "  __VERIFIER_nondet_memory(__h0, sizeof(__h0));\n");
}

TEST(PlanPointer, FlexibleArrayIsNeverViable) {
  // No room for the tail in any element of `struct Buf b[N]`.
  auto p = planFirstParam("struct Buf { int len; int data[]; };\n"
                          "void f(struct Buf *b) {}");
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, NestedFlexibleArrayIsNeverViable) {
  auto p = planFirstParam("struct Buf { int len; int data[]; };\n"
                          "struct Outer { int id; struct Buf buf; };\n"
                          "void f(struct Outer *o) {}");
  EXPECT_FALSE(p.plan.viable);
}

TEST(PlanPointer, FlexiblePointerArrayIsNeverViable) {
  auto p = planFirstParam("struct Vec { int n; char *items[]; };\n"
                          "void f(struct Vec *v) {}",
                          3);
  EXPECT_FALSE(p.plan.viable);
}
