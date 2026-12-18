// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "include/Transformer.hpp"
#include "include/Verifier.hpp"

#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

static std::string readFile(const fs::path &path) {
  std::ifstream in(path);
  std::stringstream buf;
  buf << in.rdbuf();
  return buf.str();
}

static void writeFile(const fs::path &path, const std::string &content) {
  fs::create_directories(path.parent_path());
  std::ofstream(path) << content;
}

// ---------------------------------------------------------------------------
// Stage-level tests for Verifier
// ---------------------------------------------------------------------------
//
// These run the real transform → verify chain against temporary directories:
// filtered-style .c inputs go through Transformer into transformDir, then
// Verifier re-checks/repairs them into benchmarkDir. Covered here: the
// post-transform metric re-check (strip + unharness of degraded functions,
// empty-harness discard), and benchmark finalization (.yml, .i,
// keepCompilesOnly) that used to live in the transform stage.

class VerifyStageTest : public ::testing::Test {
protected:
  fs::path tmpDir;
  fs::path filterDir;
  fs::path transformDir;
  fs::path benchmarkDir;
  fs::path configPath;

  void SetUp() override {
    tmpDir = fs::temp_directory_path() / ("verify_stage_test_" + std::to_string(getpid()));
    filterDir = tmpDir / "filtered";
    transformDir = tmpDir / "transformed";
    benchmarkDir = tmpDir / "benchmarks";
    configPath = tmpDir / "test.config";
    fs::create_directories(filterDir);
    fs::create_directories(transformDir);
    fs::create_directories(benchmarkDir);
    writeConfig();
  }

  void TearDown() override { fs::remove_all(tmpDir); }

  // Writes the config with common path settings plus any extra key lines.
  void writeConfig(const std::string &extra = "") {
    std::ofstream cfg(configPath);
    cfg << "[File Locations]\n"
        << "filterDir = " << filterDir.string() << "\n"
        << "transformDir = " << transformDir.string() << "\n"
        << "benchmarkDir = " << benchmarkDir.string() << "\n"
        << "[Debug]\n"
        << "debugLevel = 0\n"
        << extra;
  }

  // Runs the transform → verify chain over whatever is in filterDir.
  int transformAndVerify() {
    Transformer t(configPath.string());
    t.run();
    Verifier v(configPath.string());
    return v.run();
  }
};

TEST_F(VerifyStageTest, FlatFileProducesYml) {
  // add() has an additive binary op (no-overflow-eligible) but no loop, so
  // this also pins the general .yml shape without overlapping the dedicated
  // property-selection tests below.
  writeFile(filterDir / "simple.c", "int add(int a, int b) { return a + b; }\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  EXPECT_TRUE(fs::exists(benchmarkDir / "simple__add.c"));
  EXPECT_TRUE(fs::exists(benchmarkDir / "simple__add.i"));
  EXPECT_TRUE(fs::exists(benchmarkDir / "simple__add.yml"));

  // Verifier::writeHarnessHeader copies the shared harness header into
  // benchmarkDir once per run, and the #include for it must not survive into
  // the preprocessed .i (preprocessing inlines it - the .i is what a
  // verifier actually reads, so it must not depend on the header file
  // existing on disk). reach_error()'s unconditional assert(0) does leave the
  // header's path behind as an inert __FILE__ string in __assert_fail's
  // arguments - that's fine, it's just a diagnostic string, not a real
  // dependency.
  EXPECT_TRUE(fs::exists(benchmarkDir / "argv_c_harness.h"));
  EXPECT_EQ(readFile(benchmarkDir / "simple__add.i").find("#include"), std::string::npos);

  std::string yml = readFile(benchmarkDir / "simple__add.yml");
  EXPECT_NE(yml.find("input_files: 'simple__add.i'"), std::string::npos);
  EXPECT_NE(yml.find("format_version: '2.0'"), std::string::npos);
  EXPECT_NE(yml.find("no-overflow.prp"), std::string::npos);
  EXPECT_EQ(yml.find("termination.prp"), std::string::npos);
  EXPECT_NE(yml.find("language: C"), std::string::npos);
  EXPECT_NE(yml.find("language_version: c99"), std::string::npos);
  EXPECT_NE(yml.find("data_model: LP64"), std::string::npos);
}

TEST_F(VerifyStageTest, PosixDeclRaisesLanguageVersionToGnu99) {
#ifndef __linux__
  GTEST_SKIP() << "relies on glibc's standard-gated declarations";
#endif
  // Strict c99 defines __STRICT_ANSI__, so glibc hides POSIX declarations like strdup.
  writeFile(filterDir / "dup.c",
            "#include <string.h>\n#include <stdlib.h>\n"
            "int ok(int n) { char *s = strdup(\"x\"); free(s); return n > 4; }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "dup__ok.i"));
  EXPECT_NE(readFile(benchmarkDir / "dup__ok.yml").find("language_version: gnu99"),
            std::string::npos);
}

TEST_F(VerifyStageTest, GnuExtensionRaisesLanguageVersionToGnu99) {
  // c99 accepts statement expressions silently as an extension; -Werror=gnu must reject them.
  writeFile(filterDir / "se.c", "int inc(int n) { return ({ int t = n; t + 1; }); }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "se__inc.i"));
  EXPECT_NE(readFile(benchmarkDir / "se__inc.yml").find("language_version: gnu99"),
            std::string::npos);
}

TEST_F(VerifyStageTest, OmittedVariadicMacroArgumentsCompileUnderGnu) {
  // Valid GNU C; clang flags it under c23-extensions even with -std=gnu23.
  writeFile(filterDir / "dbg.c", "#define DBG(fmt, arg...) ((void)(fmt), ##arg)\n"
                                 "int f(int a) { DBG(\"x\"); return a; }\n");
  ASSERT_GE(transformAndVerify(), 1);
  EXPECT_NE(readFile(benchmarkDir / "dbg__f.yml").find("language_version: gnu99"),
            std::string::npos);
}

TEST_F(VerifyStageTest, C11FeatureRaisesLanguageVersion) {
  // gnu99 accepts _Generic silently as an extension. Not _Static_assert: under
  // strict c99 glibc's <sys/cdefs.h> emulates it with a C99-legal macro.
  writeFile(filterDir / "gen.c", "int kind(int x) { return _Generic(x, int: 1, default: 0); }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "gen__kind.i"));
  EXPECT_NE(readFile(benchmarkDir / "gen__kind.yml").find("language_version: c11"),
            std::string::npos);
}

TEST_F(VerifyStageTest, C11FeatureWithGnuExtensionGivesGnu11) {
  writeFile(filterDir / "both.c", "int kind(int x) { return ({ int t = x; "
                                  "_Generic(t, int: 1, default: 0); }); }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "both__kind.i"));
  EXPECT_NE(readFile(benchmarkDir / "both__kind.yml").find("language_version: gnu11"),
            std::string::npos);
}

TEST_F(VerifyStageTest, StandardGatedLibraryDeclRaisesLanguageVersion) {
#ifndef __linux__
  GTEST_SKIP() << "relies on glibc's standard-gated declarations";
#endif
  // glibc declares aligned_alloc only for __STDC_VERSION__ >= C11, so under
  // gnu99 the call is an implicit declaration and the .i would not compile.
  writeFile(filterDir / "al.c", "#include <stdlib.h>\n"
                                "int ok(unsigned long n) { void *p = aligned_alloc(16, n);"
                                " free(p); return n > 4; }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "al__ok.i"));
  EXPECT_NE(readFile(benchmarkDir / "al__ok.yml").find("language_version: c11"), std::string::npos);
  EXPECT_NE(readFile(benchmarkDir / "al__ok.i").find("aligned_alloc ("), std::string::npos);
}

TEST_F(VerifyStageTest, C23AttributeRaisesLanguageVersion) {
  writeFile(filterDir / "attr.c", "int add([[maybe_unused]] int a, int b) { return b + 1; }\n");

  ASSERT_GE(transformAndVerify(), 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "attr__add.i"));
  EXPECT_NE(readFile(benchmarkDir / "attr__add.yml").find("language_version: gnu23"),
            std::string::npos);
}

TEST_F(VerifyStageTest, HeaderDefinedStructIsOpaqueAndStillCompiles) {
  // The main-file constraint, end to end. IncludeFinder strips the quoted
  // #include as a *textual* edit after preprocessing has already run, so the
  // AST still holds a complete definition of struct Rect while the output
  // file will not declare it at all. Sizing the block with sizeof(struct Rect)
  // would parse fine here and then fail to compile as a benchmark, which is
  // why planPointer tests isInMainFile rather than isCompleteType.
  writeFile(filterDir / "shapes.h", "struct Rect { int w; int h; };\n");
  writeFile(filterDir / "area.c", "#include \"shapes.h\"\n"
                                  "int tag(struct Rect *r) { return r != 0; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "area__tag.c"));
  std::string out = readFile(benchmarkDir / "area__tag.c");

  // The include is gone, so the definition is gone with it.
  EXPECT_EQ(out.find("#include \"shapes.h\""), std::string::npos);
  EXPECT_EQ(out.find("struct Rect {"), std::string::npos);
  // Therefore the block must be the flat byte count, never sizeof.
  EXPECT_EQ(out.find("sizeof(struct Rect)"), std::string::npos);
  EXPECT_NE(out.find("__HAVOC_BLOCK_MAX"), std::string::npos);
  // A produced benchmark means checkCompilable passed under keepCompilesOnly.
  EXPECT_TRUE(fs::exists(benchmarkDir / "area__tag.i"));
}

TEST_F(VerifyStageTest, HeaderTypedefStructIsForwardDeclaredAndStillCompiles) {
  // Same constraint as above, but the pointee is spelled through a typedef.
  // Hoisting the struct tag is not enough here: the anonymous struct has no
  // tag, and the name the harness casts to is the typedef, which vanished with
  // the include. pointeeFwdDecl must re-declare the typedef itself against a
  // synthesized tag.
  writeFile(filterDir / "types.h", "typedef struct { int lo; int hi; } Range;\n");
  writeFile(filterDir / "span.c", "#include \"types.h\"\n"
                                  "int nonEmpty(Range *r) { return r != 0; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "span__nonEmpty.c"));
  std::string out = readFile(benchmarkDir / "span__nonEmpty.c");

  EXPECT_EQ(out.find("#include \"types.h\""), std::string::npos);
  // The typedef name is re-declared, so the cast below has something to name.
  EXPECT_NE(out.find("typedef struct __havoc_Range Range;"), std::string::npos)
      << "missing typedef forward declaration; output was:\n"
      << out;
  // Opaque: an aligned byte buffer, nondet-filled on the stack, cast to Range*
  // at the call. No sizeof(Range) — the type has no definition in the output.
  EXPECT_NE(out.find("(Range *)__h"), std::string::npos);
  EXPECT_NE(out.find("unsigned char __h"), std::string::npos);
  EXPECT_EQ(out.find("sizeof(Range)"), std::string::npos);
  // A produced benchmark means checkCompilable passed under keepCompilesOnly:
  // without the typedef the cast is an unknown type name and this file is gone.
  EXPECT_TRUE(fs::exists(benchmarkDir / "span__nonEmpty.i"));
}

TEST_F(VerifyStageTest, HeaderEnumPointerIsForwardDeclaredAndStillCompiles) {
  // A complete enum defined only in a stripped header: the main-file test must
  // treat it like any other tag, dropping it to Opaque rather than sizing a
  // bare int-like Block that names an enum the output no longer declares. The
  // enum tag is then hoisted so the cast compiles.
  writeFile(filterDir / "palette.h", "enum Color { RED, GREEN, BLUE };\n");
  writeFile(filterDir / "pick.c", "#include \"palette.h\"\n"
                                  "int is_set(enum Color *c) { return c != 0; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "pick__is_set.c"));
  std::string out = readFile(benchmarkDir / "pick__is_set.c");

  EXPECT_EQ(out.find("#include \"palette.h\""), std::string::npos);
  // The enum tag is hoisted, so the opaque cast to enum Color* has something to
  // name; the storage is the aligned byte buffer, never sized as an enum array.
  EXPECT_NE(out.find("enum Color;"), std::string::npos) << "missing enum forward declaration:\n"
                                                        << out;
  EXPECT_NE(out.find("(enum Color *)__h"), std::string::npos);
  EXPECT_NE(out.find("unsigned char __h"), std::string::npos);
  // A produced benchmark means checkCompilable passed under keepCompilesOnly.
  EXPECT_TRUE(fs::exists(benchmarkDir / "pick__is_set.i"));
}

TEST_F(VerifyStageTest, MainFileTypedefIsNotRedeclared) {
  // The mirror case: a typedef defined in the .c itself survives into the
  // output on its own. Re-declaring it against a synthesized tag would name a
  // second, incompatible type, so pointeeFwdDecl must stay quiet — and because
  // the definition is in the main file, the block is sized with sizeof.
  writeFile(filterDir / "local.c", "typedef struct { int lo; int hi; } Range;\n"
                                   "int nonEmpty(Range *r) { return r->hi > r->lo; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  std::string out = readFile(benchmarkDir / "local__nonEmpty.c");

  EXPECT_EQ(out.find("__havoc_Range"), std::string::npos)
      << "synthesized tag leaked for a main-file typedef; output was:\n"
      << out;
  // Sized with the real type: the harness declares typed Range storage, not the
  // opaque `unsigned char[...]` byte buffer a header-only type would get. (The
  // __HAVOC_BLOCK_MAX *macro* is always defined alongside the other bounds,
  // so its presence is not the signal — the buffer declaration is.)
  EXPECT_NE(out.find("Range __h"), std::string::npos);
  EXPECT_EQ(out.find("unsigned char __h"), std::string::npos);
  EXPECT_TRUE(fs::exists(benchmarkDir / "local__nonEmpty.i"));
}

TEST_F(VerifyStageTest, PreprocessStripsFloatNNTypedefs) {
  // <stdio.h> transitively pulls in glibc's bits/floatn-common.h, whose
  // fallback typedefs for the C23 extended float types CBMC treats as
  // reserved builtin names and aborts on. No generated code ever spells
  // _Float32 etc., so Verifier::preprocess must strip those typedef lines
  // from the .i without touching anything else.
  writeFile(filterDir / "prints.c", "#include <stdio.h>\n"
                                    "int identity(int x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "prints__identity.i"));
  std::string i = readFile(benchmarkDir / "prints__identity.i");
  EXPECT_EQ(i.find("_Float"), std::string::npos);
}

TEST_F(VerifyStageTest, PreprocessStripsUnusedCfloat128Typedef) {
#ifndef __linux__
  GTEST_SKIP() << "__mode__(__TC__) is unsupported on Darwin targets";
#endif
  // glibc >= 2.41 emits this typedef for clang from <stdlib.h>; CPAchecker's parser rejects its
  // __mode__(__TC__) attribute. Spelled out here so the test doesn't depend on the host's glibc.
  writeFile(filterDir / "cf.c",
            "typedef _Complex float __cfloat128 __attribute__ ((__mode__ (__TC__)));\n"
            "int identity(int x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "cf__identity.i"));
  std::string i = readFile(benchmarkDir / "cf__identity.i");
  EXPECT_EQ(i.find("__cfloat128"), std::string::npos) << i;
}

TEST_F(VerifyStageTest, PreprocessKeepsUsedCfloat128Typedef) {
#ifndef __linux__
  GTEST_SKIP() << "__mode__(__TC__) is unsupported on Darwin targets";
#endif
  // Negative: once anything else names __cfloat128 (glibc's <complex.h> prototypes do under
  // _GNU_SOURCE), dropping the typedef would leave the type undeclared.
  writeFile(filterDir / "cfused.c",
            "typedef _Complex float __cfloat128 __attribute__ ((__mode__ (__TC__)));\n"
            "typedef __cfloat128 mycomplex;\n"
            "int identity(int x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "cfused__identity.i"));
  std::string i = readFile(benchmarkDir / "cfused__identity.i");
  EXPECT_NE(i.find("typedef _Complex float __cfloat128"), std::string::npos) << i;
}

// A configured sysroot replaces the host's system headers in every clang
// invocation, so the .i inlines the sysroot's <stdio.h> and nothing of glibc's.
TEST_F(VerifyStageTest, PreprocessUsesConfiguredSysroot) {
  fs::path sysroot = tmpDir / "sysroot";
  writeFile(sysroot / "usr" / "include" / "stdio.h", "extern int argv_sysroot_marker;\n");
  writeFile(sysroot / "usr" / "include" / "stdlib.h", "void abort(void);\n");
  writeFile(sysroot / "usr" / "include" / "assert.h", "#define assert(e) ((void)0)\n");
  writeConfig("sysroot = " + sysroot.string() + "\n");
  writeFile(filterDir / "prints.c", "#include <stdio.h>\n"
                                    "int identity(int x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "prints__identity.i"));
  std::string i = readFile(benchmarkDir / "prints__identity.i");
  EXPECT_NE(i.find("argv_sysroot_marker"), std::string::npos);
  EXPECT_EQ(i.find("FILE"), std::string::npos);
}

// The harness's assert() expands __FILE__; the .i must not bake in where this
// machine happened to write the benchmark.
TEST_F(VerifyStageTest, PreprocessOmitsOutputDirFromFileMacro) {
  writeFile(filterDir / "plain.c", "int identity(int x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  std::string i = readFile(benchmarkDir / "plain__identity.i");
  EXPECT_NE(i.find("\"argv_c_harness.h\""), std::string::npos);
  EXPECT_EQ(i.find(benchmarkDir.string()), std::string::npos);
}

TEST_F(VerifyStageTest, PreprocessDedupesExactDuplicateTypedefLines) {
  // A duplicate typedef is legal C (redeclaring to the same type is allowed
  // any number of times) and Transform never touches typedefs, so this
  // survives untouched into the .i. Real occurrences come from glibc pulling
  // the same typedef (e.g. size_t) in through more than one internal header
  // path; some verifier frontends (Ultimate Automizer) reject the
  // redeclaration anyway, so Verifier::preprocess drops the exact repeat.
  writeFile(filterDir / "dup.c", "typedef unsigned int myuint;\n"
                                 "typedef unsigned int myuint;\n"
                                 "int identity(myuint x) { return x; }\n");

  int count = transformAndVerify();

  ASSERT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "dup__identity.i"));
  std::string i = readFile(benchmarkDir / "dup__identity.i");
  int occurrences = 0;
  for (size_t pos = 0; (pos = i.find("typedef unsigned int myuint;", pos)) != std::string::npos;
       pos += 1)
    ++occurrences;
  EXPECT_EQ(occurrences, 1) << i;
}

TEST_F(VerifyStageTest, PreprocessKeepsDifferingTypedefsOfSameName) {
  // Negative: two typedefs of the same name to genuinely DIFFERENT types is a
  // real conflict, not redundant noise. Deduping by exact text must not touch
  // it - this is not something Verifier::preprocess should ever "fix" (the
  // compile check upstream is what should have caught it).
  writeFile(filterDir / "conflict.c", "typedef unsigned int myuint;\n"
                                      "typedef int myuint;\n"
                                      "int identity(int x) { return x; }\n");

  transformAndVerify();

  // The second, conflicting redeclaration makes this fail to compile, so
  // under keepCompilesOnly (the default) it is never finalized to a .i.
  EXPECT_FALSE(fs::exists(benchmarkDir / "conflict__identity.i"));
}

// ---------------------------------------------------------------------------
// selectProperties: which .prp files get attached, based on the fresh
// per-function counts taken after transform (see CountingVisitor::Complexity).
// ---------------------------------------------------------------------------

TEST_F(VerifyStageTest, LoopOnlySourceGetsTerminationNotOverflow) {
  // A pure loop with no arithmetic operators: increments (i++) come from
  // UnaryOperator, but the loop guard/body here does no +,-,*,<<,>> at all,
  // so Operations should stay at 0 and no-overflow.prp should not appear.
  writeFile(filterDir / "loopy.c", "void spin(int n) {\n"
                                   "  int i = 0;\n"
                                   "  while (i != n) {\n"
                                   "    i = n;\n"
                                   "  }\n"
                                   "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "loopy__spin.yml"));
  std::string yml = readFile(benchmarkDir / "loopy__spin.yml");
  EXPECT_NE(yml.find("termination.prp"), std::string::npos);
  EXPECT_EQ(yml.find("no-overflow.prp"), std::string::npos);
}

TEST_F(VerifyStageTest, ArithmeticOnlySourceGetsOverflowNotTermination) {
  // No loop anywhere, but a multiplicative op gives Operations > 0.
  writeFile(filterDir / "mul.c", "int scale(int a, int b) { return a * b; }\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "mul__scale.yml"));
  std::string yml = readFile(benchmarkDir / "mul__scale.yml");
  EXPECT_NE(yml.find("no-overflow.prp"), std::string::npos);
  EXPECT_EQ(yml.find("termination.prp"), std::string::npos);
}

TEST_F(VerifyStageTest, PlainSourceFallsBackToTrivialUnreachCall) {
  // No loop, no arithmetic, no memory access: only main's `if (0) reach_error();`
  // stub is left to check, so unreach-call is attached as trivially true.
  writeFile(filterDir / "flat.c", "int identity(int a) { return a; }\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "flat__identity.yml"));
  std::string yml = readFile(benchmarkDir / "flat__identity.yml");
  EXPECT_EQ(yml.find("termination.prp"), std::string::npos);
  EXPECT_EQ(yml.find("no-overflow.prp"), std::string::npos);
  EXPECT_NE(yml.find("# No property selected"), std::string::npos) << yml;
  EXPECT_NE(yml.find("  - property_file: ../properties/unreach-call.prp\n"), std::string::npos)
      << yml;
  EXPECT_EQ(yml.find("expected_verdict"), std::string::npos) << yml;
}

TEST_F(VerifyStageTest, IntrinsicUseIsDiscarded) {
  writeFile(filterDir / "simd.c", "#include <emmintrin.h>\n"
                                  "int twice(int a) { return a + a; }\n");
#if defined(__x86_64__) || defined(__i386__) // elsewhere __builtin_ia32_* is no builtin
  writeFile(filterDir / "builtin.c",
            "typedef double v2df __attribute__((__vector_size__(16)));\n"
            "int mask(double a) { v2df v = {a, a}; return __builtin_ia32_movmskpd(v); }\n");
#endif
  writeFile(filterDir / "plain.c", "int thrice(int a) { return a * 3; }\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 1);
  EXPECT_FALSE(fs::exists(benchmarkDir / "simd__twice.yml"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "builtin__mask.yml"));
  EXPECT_TRUE(fs::exists(benchmarkDir / "plain__thrice.yml"));
}

TEST_F(VerifyStageTest, PropertiesFollowTheHarnessedFunctionOnly) {
  // Both bodies are in both benchmarks, but only the harnessed one runs, so
  // spin's loop must not put termination on scale's task. spin's loop must
  // have an observable side effect (mutating the parameter n), or
  // HavocCallsVisitor's no-op pruning drops it.
  writeFile(filterDir / "both.c", "int spin(int n) {\n"
                                  "  for (int i = 0; i < n; i++) {\n"
                                  "    n += i;\n"
                                  "  }\n"
                                  "  return n;\n"
                                  "}\n"
                                  "int scale(int a, int b) { return a * b; }\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 1); // one input file
  ASSERT_TRUE(fs::exists(benchmarkDir / "both__spin.yml"));
  ASSERT_TRUE(fs::exists(benchmarkDir / "both__scale.yml"));
  std::string spinYml = readFile(benchmarkDir / "both__spin.yml");
  std::string scaleYml = readFile(benchmarkDir / "both__scale.yml");
  EXPECT_NE(spinYml.find("termination.prp"), std::string::npos) << spinYml;
  EXPECT_NE(scaleYml.find("no-overflow.prp"), std::string::npos) << scaleYml;
  EXPECT_EQ(scaleYml.find("termination.prp"), std::string::npos) << scaleYml;
}

TEST_F(VerifyStageTest, EachHarnessedFunctionGetsItsOwnBenchmark) {
  writeFile(filterDir / "multi.c", "int add(int a, int b) { return a + b; }\n"
                                   "int sub(int a, int b) { return a - b; }\n");

  transformAndVerify();

  for (const char *name : {"multi__add", "multi__sub"})
    for (const char *ext : {".c", ".yml", ".i"})
      EXPECT_TRUE(fs::exists(benchmarkDir / (std::string(name) + ext))) << name << ext;
  EXPECT_FALSE(fs::exists(benchmarkDir / "multi.c")); // combined file is only for the compile check

  std::string addOut = readFile(benchmarkDir / "multi__add.c");
  std::string subOut = readFile(benchmarkDir / "multi__sub.c");
  std::string addMain = addOut.substr(addOut.find("int main(void)"));
  std::string subMain = subOut.substr(subOut.find("int main(void)"));
  EXPECT_NE(addMain.find("add("), std::string::npos) << addOut;
  EXPECT_EQ(addMain.find("sub("), std::string::npos) << addOut;
  EXPECT_NE(subMain.find("sub("), std::string::npos) << subOut;
  EXPECT_EQ(subMain.find("add("), std::string::npos) << subOut;

  // Siblings' bodies are kept: the benchmarks differ only in main.
  EXPECT_EQ(addOut.substr(0, addOut.find("int main(void)")),
            subOut.substr(0, subOut.find("int main(void)")));
}

TEST_F(VerifyStageTest, PointerDerefSourceGetsMemsafetyProperty) {
  // arr[i] is an ArraySubscriptExpr, which CountingVisitor flags as
  // PointerDeref. Keep the array local rather than a pointer param: params
  // are only harnessed when every one has a primitive nondet suffix
  // (MainGenConsumer::verifierSuffixForType), so a pointer param currently
  // leaves the function unharnessed and the file discarded (no calls at all).
  writeFile(filterDir / "deref.c", "void access(void) {\n"
                                   "  int arr[4];\n"
                                   "  int i = 0;\n"
                                   "  arr[i] = 1;\n"
                                   "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "deref__access.yml"));
  std::string yml = readFile(benchmarkDir / "deref__access.yml");
  EXPECT_NE(yml.find("valid-memsafety.prp"), std::string::npos);
}

TEST_F(VerifyStageTest, MallocFreeSourceGetsMemsafetyProperty) {
  // malloc/free are MemAlloc/MemFree signals; either alone should select
  // valid-memsafety.prp (it bundles deref/free/memtrack CHECKs in one file).
  writeFile(filterDir / "alloc.c", "#include <stdlib.h>\n"
                                   "void make_and_drop(int n) {\n"
                                   "  int *buf = malloc(n * sizeof(int));\n"
                                   "  free(buf);\n"
                                   "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "alloc__make_and_drop.yml"));
  std::string yml = readFile(benchmarkDir / "alloc__make_and_drop.yml");
  EXPECT_NE(yml.find("valid-memsafety.prp"), std::string::npos);
}

TEST_F(VerifyStageTest, DegradedFunctionIsStrippedAndUnharnessed) {
  // worker's only loop exists to drive the void call to helper; havocking
  // drops that call and prunes the emptied loop, so worker falls below a
  // ForLoops >= 1 threshold it met before the transform. helper keeps its
  // loop. The verify stage must strip worker everywhere, discard worker's own
  // benchmark (its harness empties), and still produce helper's.
  writeConfig("[Complexity Requirements]\nForLoops = 1,9999\n");
  writeFile(filterDir / "degraded.c", "void helper(int x) {\n"
                                      "  for (int i = 0; i < x; i++) x += i;\n"
                                      "}\n"
                                      "int worker(int n) {\n"
                                      "  for (int i = 0; i < n; i++) helper(i);\n"
                                      "  return n;\n"
                                      "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "degraded__helper.c"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "degraded__worker.c"));

  std::string src = readFile(benchmarkDir / "degraded__helper.c");
  // helper is still harnessed; worker's body is stripped in its sibling's benchmark too.
  EXPECT_NE(src.find("helper(__VERIFIER_nondet_int());"), std::string::npos);
  EXPECT_EQ(src.find("worker(__VERIFIER_nondet_int());"), std::string::npos);
  EXPECT_EQ(src.find("return n;"), std::string::npos);
}

TEST_F(VerifyStageTest, HarnessEmptyAfterRepairIsDiscarded) {
  // Same input, but a threshold no function meets post-transform: helper has
  // one loop (needs two), worker has none once its loop is pruned. Every
  // harness call is repaired away, so no benchmark must be produced.
  writeConfig("[Complexity Requirements]\nForLoops = 2,9999\n");
  writeFile(filterDir / "degraded.c", "void helper(int x) {\n"
                                      "  for (int i = 0; i < x; i++) x += i;\n"
                                      "}\n"
                                      "int worker(int n) {\n"
                                      "  for (int i = 0; i < n; i++) helper(i);\n"
                                      "  return n;\n"
                                      "}\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 0);
  for (const char *name : {"degraded__helper", "degraded__worker"}) {
    EXPECT_FALSE(fs::exists(benchmarkDir / (std::string(name) + ".c")));
    EXPECT_FALSE(fs::exists(benchmarkDir / (std::string(name) + ".yml")));
  }
}

TEST_F(VerifyStageTest, KeepCompilesOnlyDiscardsUndefinedTypes) {
  // Uses a type from a local header that gets stripped during transform -
  // the transformed file parses but won't compile, so keepCompilesOnly
  // (default true) should discard it in the verify stage. The param is an int
  // so the function stays harnessable and the file actually reaches verify.
  writeFile(filterDir / "local_types.h", "typedef struct { int id; } widget_t;\n");
  writeFile(filterDir / "badtype.c", "#include \"local_types.h\"\n"
                                     "int process(int n) {\n"
                                     "  widget_t w;\n"
                                     "  w.id = n;\n"
                                     "  return w.id + 1;\n"
                                     "}\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 0);
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype.c"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype__process.c"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype__process.yml"));
}

TEST_F(VerifyStageTest, AssertRewriteAddsUnreachCallProperty) {
  // assert(cond) is rewritten to reach_error() by the transform stage;
  // reach_error must be exempt from the post-transform threshold re-check
  // (isVerifierGenerated) or its trivial body would get stripped, and its
  // presence in the reparsed counts should add unreach-call.prp.
  writeFile(filterDir / "checked.c", "#include <assert.h>\n"
                                     "int add(int a, int b) {\n"
                                     "  int r = a + b;\n"
                                     "  assert(r >= a);\n"
                                     "  return r;\n"
                                     "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "checked__add.c"));
  ASSERT_TRUE(fs::exists(benchmarkDir / "checked__add.yml"));

  std::string src = readFile(benchmarkDir / "checked__add.c");
  // reach_error() is defined unconditionally in argv_c_harness.h now, not
  // per-file; only the rewritten call site and the runtime include remain
  // in the .c itself.
  EXPECT_NE(src.find("((r >= a) ? (void)0 : reach_error());"), std::string::npos);
  EXPECT_NE(src.find("#include \"argv_c_harness.h\""), std::string::npos);

  std::string yml = readFile(benchmarkDir / "checked__add.yml");
  EXPECT_NE(yml.find("unreach-call.prp"), std::string::npos);
}

TEST_F(VerifyStageTest, UnreachCallFollowsTheHarnessedFunctionOnly) {
  // sub's body ships in add's benchmark too, but main never reaches it.
  writeFile(filterDir / "sibling.c", "#include <assert.h>\n"
                                     "int add(int a, int b) {\n"
                                     "  int r = a + b;\n"
                                     "  assert(r >= a);\n"
                                     "  return r;\n"
                                     "}\n"
                                     "int sub(int a, int b) { return a - b; }\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "sibling__add.yml"));
  ASSERT_TRUE(fs::exists(benchmarkDir / "sibling__sub.yml"));
  std::string addYml = readFile(benchmarkDir / "sibling__add.yml");
  std::string subYml = readFile(benchmarkDir / "sibling__sub.yml");
  EXPECT_NE(addYml.find("unreach-call.prp"), std::string::npos) << addYml;
  EXPECT_EQ(subYml.find("unreach-call.prp"), std::string::npos) << subYml;
}

TEST_F(VerifyStageTest, ArgcArgvMainSurvivesVerify) {
  // original_main takes (int, char**): the verify re-check must not trip
  // over its unsupported params (no param check post-transform) and the
  // synthesized argv harness in main must be left alone.
  writeFile(filterDir / "withmain.c", "int main(int argc, char *argv[]) {\n"
                                      "  return argc;\n"
                                      "}\n");

  int count = transformAndVerify();

  EXPECT_GE(count, 1);
  ASSERT_TRUE(fs::exists(benchmarkDir / "withmain__original_main.c"));

  std::string src = readFile(benchmarkDir / "withmain__original_main.c");
  EXPECT_NE(src.find("original_main(argc, __havoc_argv_fill(argc));"), std::string::npos);
}

// The counterpart to KeepCompilesOnlyDiscardsUndefinedTypes: with the flag
// off, the non-compiling .c is kept for inspection - no .yml, no .i - and the
// worker pool must not treat that decline as residue to clean up.
TEST_F(VerifyStageTest, KeepCompilesOnlyFalseKeepsNonCompilingSource) {
  writeConfig("keepCompilesOnly = false\n");
  writeFile(filterDir / "local_types.h", "typedef struct { int id; } widget_t;\n");
  // An int param keeps the function harnessable, so transform emits a real
  // main and the file survives to verify; widget_t is only declared in the
  // local header transform strips, so the result parses but will not compile.
  writeFile(filterDir / "badtype.c", "#include \"local_types.h\"\n"
                                     "int process(int n) {\n"
                                     "  widget_t w;\n"
                                     "  w.id = n;\n"
                                     "  return w.id + 1;\n"
                                     "}\n");

  int count = transformAndVerify();

  EXPECT_EQ(count, 0);
  // Kept whole, unsplit: the compile check runs before the split.
  EXPECT_TRUE(fs::exists(benchmarkDir / "badtype.c"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype.yml"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype.i"));
  EXPECT_FALSE(fs::exists(benchmarkDir / "badtype__process.c"));
}
