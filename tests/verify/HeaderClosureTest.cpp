// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "Filterer.hpp"
#include "include/Transformer.hpp"
#include "include/Verifier.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <sstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// End-to-end tests for declaration + macro closure over project-local headers.
// ---------------------------------------------------------------------------
//
// These run the whole filter → transform → verify chain, unlike VerifyStageTest
// which starts at transform: closure runs in the *filter* stage, so a test that
// skips filter would exercise none of it.
//
// The verify stage compile-checks under keepCompilesOnly, so a produced
// benchmark is itself the strongest assertion here — the .c has to stand alone
// with every local header gone. The string checks pin down *how* it stands
// alone, so a regression that merely re-broke the mechanism differently would
// still be caught.

class HeaderClosureTest : public ::testing::Test {
protected:
  fs::path tmpDir;
  fs::path repoDir; // the "database": .c files and their local headers
  fs::path filterDir;
  fs::path transformDir;
  fs::path benchmarkDir;
  fs::path configPath;

  void SetUp() override {
    tmpDir = fs::temp_directory_path() / ("header_closure_test_" + std::to_string(getpid()));
    repoDir = tmpDir / "repo";
    filterDir = tmpDir / "filtered";
    transformDir = tmpDir / "transformed";
    benchmarkDir = tmpDir / "benchmarks";
    configPath = tmpDir / "test.config";
    fs::create_directories(repoDir);

    std::ofstream cfg(configPath);
    cfg << "[File Locations]\n"
        << "databaseDir = " << repoDir.string() << "\n"
        << "filterDir = " << filterDir.string() << "\n"
        << "transformDir = " << transformDir.string() << "\n"
        << "benchmarkDir = " << benchmarkDir.string() << "\n"
        << "[Debug]\n"
        << "debugLevel = 0\n";
  }

  void TearDown() override { fs::remove_all(tmpDir); }

  void writeRepoFile(const std::string &name, const std::string &content) {
    fs::path path = repoDir / name;
    fs::create_directories(path.parent_path());
    std::ofstream(path) << content;
  }

  static std::string readFile(const fs::path &path) {
    std::ifstream in(path);
    std::stringstream buf;
    buf << in.rdbuf();
    return buf.str();
  }

  /** @brief Runs the full pipeline and returns the benchmark harnessing `functionName`
   *  out of `name`; the filter stage's output is kept in filtered(). */
  std::string runPipeline(const std::string &name, const std::string &functionName) {
    Filterer f(configPath.string());
    f.run();
    Transformer t(configPath.string());
    t.setDatabaseDir(repoDir.string());
    t.run();
    Verifier v(configPath.string());
    _benchmarks = v.run();
    _filtered = readFile(filterDir / name);
    std::string flat = fs::path(name).replace_extension().string();
    std::replace(flat.begin(), flat.end(), '/', '_');
    return readFile(benchmarkDir / (flat + "__" + functionName + ".c"));
  }

  int benchmarks() const { return _benchmarks; }
  const std::string &filtered() const { return _filtered; }

private:
  int _benchmarks = 0;
  std::string _filtered;
};

// --- macro closure ---------------------------------------------------------

TEST_F(HeaderClosureTest, ObjectLikeMacroInArrayBoundIsReEmitted) {
  // The case the declaration closure structurally cannot reach: by the time an
  // AST exists, buf is an array of 64 with a macro-expansion SourceLocation and
  // no decl to walk back to. Only the preprocessor ever saw BUFSIZE.
  writeRepoFile("sizes.h", "#define BUFSIZE 64\n");
  writeRepoFile("buf.c", "#include \"sizes.h\"\n"
                         "int first(int n) {\n"
                         "  char buf[BUFSIZE];\n"
                         "  buf[0] = (char)n;\n"
                         "  return buf[0];\n"
                         "}\n");

  std::string out = runPipeline("buf.c", "first");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("#define BUFSIZE 64"), std::string::npos) << out;
  EXPECT_EQ(out.find("#include \"sizes.h\""), std::string::npos);
  // Re-emitted, not expanded: the .c stays auditable.
  EXPECT_NE(out.find("char buf[BUFSIZE]"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, MacroOnlyTestedByConditionalsIsReEmitted) {
  // #ifdef, #ifndef and defined() expand nothing, yet pick a branch: without the definitions the
  // output would compile the other branches.
  writeRepoFile("config.h", "#define HAVE_FAST 1\n"
                            "#define HAVE_WIDE 1\n"
                            "#define HAVE_DEBUG 1\n");
  writeRepoFile("cfg.c", "#include \"config.h\"\n"
                         "int pick(int n) {\n"
                         "#ifdef HAVE_FAST\n"
                         "  n += 1;\n"
                         "#endif\n"
                         "#if defined(HAVE_WIDE)\n"
                         "  n += 2;\n"
                         "#endif\n"
                         "#ifndef HAVE_DEBUG\n"
                         "  n += 4;\n"
                         "#endif\n"
                         "  return n;\n"
                         "}\n");

  std::string out = runPipeline("cfg.c", "pick");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  for (const char *name : {"HAVE_FAST", "HAVE_WIDE", "HAVE_DEBUG"})
    EXPECT_NE(out.find(std::string("#define ") + name + " 1"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, FunctionLikeMacroAndItsNestedMacroAreReEmitted) {
  // TRIPLE's body names SCALE, so re-emitting TRIPLE alone leaves the output
  // referencing an undefined identifier. The macro closure has to be transitive.
  writeRepoFile("math.h", "#define SCALE 3\n"
                          "#define TRIPLE(x) ((x) * SCALE)\n");
  writeRepoFile("scale.c", "#include \"math.h\"\n"
                           "int thrice(int n) { return TRIPLE(n); }\n");

  std::string out = runPipeline("scale.c", "thrice");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("#define TRIPLE(x) ((x) * SCALE)"), std::string::npos) << out;
  EXPECT_NE(out.find("#define SCALE 3"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, MacroFromSurvivingSystemIncludeIsNotReEmitted) {
  // Negative. System headers are included *by reference* — the target machine
  // has them. Re-emitting EOF would be a redefinition of something <stdio.h>
  // still provides, and would start the slide toward inlining glibc.
  writeRepoFile("tag.h", "#define SENTINEL 7\n");
  writeRepoFile("eof.c", "#include <stdio.h>\n"
                         "#include \"tag.h\"\n"
                         "int at_end(int c) { return c == EOF ? SENTINEL : 0; }\n");

  std::string out = runPipeline("eof.c", "at_end");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(out.find("#define EOF"), std::string::npos) << out;
  EXPECT_NE(out.find("#include <stdio.h>"), std::string::npos) << out;
  // The local macro alongside it still comes through, so this is not just
  // asserting that nothing happened.
  EXPECT_NE(out.find("#define SENTINEL 7"), std::string::npos) << out;
}

// --- declaration closure ---------------------------------------------------

TEST_F(HeaderClosureTest, HeaderStructIsInlinedAndSizedExactly) {
  // The payoff. Before closure, a header-defined struct was havocked as a flat
  // __HAVOC_BLOCK_MAX byte block, because planPointer tests isInMainFile and
  // the definition was about to be deleted. Inlining it makes that test true,
  // so the harness declares real Point-typed storage instead.
  writeRepoFile("point.h", "struct Point { int x; int y; };\n");
  writeRepoFile("area.c", "#include \"point.h\"\n"
                          "int area(struct Point *p) { return p->x * p->y; }\n");

  std::string out = runPipeline("area.c", "area");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("struct Point { int x; int y; };"), std::string::npos) << out;
  EXPECT_NE(out.find("struct Point __h"), std::string::npos) << out;
  EXPECT_EQ(out.find("unsigned char __h"), std::string::npos)
      << "sized Point storage should not fall back to the opaque byte block:\n"
      << out;
  EXPECT_TRUE(fs::exists(benchmarkDir / "area__area.i"));
}

TEST_F(HeaderClosureTest, TrailingRecordAttributesSurviveInlining) {
  // Attributes after `}` or after a typedef's declarator are outside the decl's source range. The
  // static asserts fail the verify stage's compile check if either attribute is dropped.
  writeRepoFile("wire.h", "#define PACKED __attribute__((packed))\n"
                          "struct hdr { int len; char tag; } PACKED;\n"
                          "#define ALIGNED __attribute__((aligned(16)))\n"
                          "typedef int wide_t ALIGNED;\n");
  writeRepoFile("wire.c", "#include \"wire.h\"\n"
                          "_Static_assert(sizeof(struct hdr) == 5, \"hdr unpacked\");\n"
                          "_Static_assert(_Alignof(wide_t) == 16, \"wide_t unaligned\");\n"
                          "int tag_of(struct hdr *h, wide_t w) { return h->tag + w; }\n");

  std::string out = runPipeline("wire.c", "tag_of");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(filtered().find("struct hdr { int len; char tag; } PACKED;"), std::string::npos)
      << filtered();
  EXPECT_NE(filtered().find("typedef int wide_t ALIGNED;"), std::string::npos) << filtered();
  EXPECT_NE(out.find("#define PACKED __attribute__((packed))"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, RecordWithTrailingDeclaratorIsEmittedOnce) {
  // `struct cfg {...} defaults;` yields a RecordDecl and a VarDecl over the same text; extending
  // the record to its `;` must not emit the definition twice.
  writeRepoFile("cfg.h", "struct cfg { int n; } defaults;\n");
  writeRepoFile("use.c", "#include \"cfg.h\"\n"
                         "int limit(int k) { return k < defaults.n ? k : defaults.n; }\n");

  std::string out = runPipeline("use.c", "limit");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  size_t first = filtered().find("struct cfg { int n; }");
  ASSERT_NE(first, std::string::npos) << filtered();
  EXPECT_EQ(filtered().find("struct cfg { int n; }", first + 1), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, NestedHeaderDeclsPrecedeTheParentDeclsAfterTheirInclude) {
  // zlib's shape: zlib.h includes zconf.h, then declares prototypes using its typedefs. The
  // nested file is entered later, so its raw offsets sort after the parent's.
  writeRepoFile("zconf.h", "typedef unsigned long uLong;\n");
  writeRepoFile("zlib.h", "#include \"zconf.h\"\n"
                          "uLong adler32(uLong adler);\n");
  writeRepoFile("adler.c", "#include \"zlib.h\"\n"
                           "uLong step(uLong a) { return adler32(a) + 1; }\n");

  runPipeline("adler.c", "step");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  size_t typedefAt = filtered().find("typedef unsigned long uLong;");
  size_t protoAt = filtered().find("uLong adler32(uLong adler);");
  ASSERT_NE(typedefAt, std::string::npos) << filtered();
  ASSERT_NE(protoAt, std::string::npos) << filtered();
  EXPECT_LT(typedefAt, protoAt) << filtered();
}

TEST_F(HeaderClosureTest, LibraryBuiltinDeclaredInLocalHeaderKeepsItsReturnType) {
  // The canonical declaration of a library builtin is clang's implicit one, which spans only the
  // name.
  writeRepoFile("mymath.h", "double sqrt(double);\n");
  writeRepoFile("root.c", "#include \"mymath.h\"\n"
                          "double root(double x) { double r = sqrt(x); return r + 1.0; }\n");

  runPipeline("root.c", "root");

  EXPECT_NE(filtered().find("double sqrt(double);"), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, EnumeratorInHeaderFieldArrayBoundIsInlined) {
  // The field's type only keeps the evaluated bound; KEX_MAX lives in its TypeLoc.
  writeRepoFile("conf.h", "enum { KEX_DH, KEX_RSA, KEX_MAX };\n"
                          "typedef struct Conf { int kexlist[KEX_MAX]; int n; } Conf;\n");
  writeRepoFile("ssh.c", "#include \"conf.h\"\n"
                         "int first_kex(Conf *c) { return c->kexlist[0] + c->n; }\n");

  std::string out = runPipeline("ssh.c", "first_kex");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("KEX_MAX };"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, LeadingByteOrderMarkIsDroppedBelowInsertedText) {
  writeRepoFile("sizes.h", "#define BUFSIZE 64\n");
  writeRepoFile("bom.c",
                "\xEF\xBB\xBF#include \"sizes.h\"\n"
                "int first(int n) { char buf[BUFSIZE]; buf[0] = (char)n; return buf[0]; }\n");

  std::string out = runPipeline("bom.c", "first");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(filtered().find("\xEF\xBB\xBF"), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, IntrinsicHeaderInLocalHeaderIsReEmittedOnlyWhenNeeded) {
  writeRepoFile("simd.h", "#include <emmintrin.h>\n"
                          "#define SCALE 4\n"
                          "typedef __m128i lanes;\n");
  writeRepoFile("plain.c", "#include \"simd.h\"\n"
                           "int scaled(int n) { return n * SCALE; }\n");
  writeRepoFile("vec.c", "#include \"simd.h\"\n"
                         "int nonnull(lanes *v) { return v != 0; }\n");

  std::string plain = runPipeline("plain.c", "scaled");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(filtered().find("intrin.h"), std::string::npos) << filtered();
  std::string vec = readFile(filterDir / "vec.c");
  EXPECT_NE(vec.find("#include <emmintrin.h>"), std::string::npos) << vec;
}

TEST_F(HeaderClosureTest, SystemIncludeReachedThroughLocalHeaderIsReEmitted) {
  // An inlined decl can depend on a system type. size_t is reachable only via
  // types.h's own #include <stddef.h>, and that directive vanishes with the
  // header — so it has to be re-emitted, or the inlined typedef names nothing.
  writeRepoFile("types.h", "#include <stddef.h>\n"
                           "typedef struct { size_t n; } Buf;\n");
  writeRepoFile("count.c", "#include \"types.h\"\n"
                           "int nonempty(Buf *b) { return b->n > 0; }\n");

  std::string out = runPipeline("count.c", "nonempty");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("#include <stddef.h>"), std::string::npos) << out;
  EXPECT_NE(out.find("size_t n;"), std::string::npos) << out;
  // Complete definition inlined, so real Buf-typed storage is declared rather
  // than falling back to the opaque byte block.
  EXPECT_NE(out.find("Buf __h"), std::string::npos) << out;
  EXPECT_EQ(out.find("unsigned char __h"), std::string::npos)
      << "sized Buf storage should not fall back to the opaque byte block:\n"
      << out;
}

TEST_F(HeaderClosureTest, ClimbNeverSettlesOnAPrivateSystemHeader) {
#ifndef __GLIBC__
  GTEST_SKIP() << "relies on glibc declaring FILE in <bits/types/FILE.h>";
#endif
  // The quoted "stdio.h" is the only public hop above FILE's home header, so the
  // climb's sole angled candidate is glibc's private <bits/types/FILE.h>.
  writeRepoFile("local.h", "#include \"stdio.h\"\n");
  writeRepoFile("use.c", "#include \"local.h\"\n"
                         "int use(FILE *f) { return f != 0; }\n");

  runPipeline("use.c", "use");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(filtered().find("bits/"), std::string::npos) << filtered();
  EXPECT_NE(filtered().find("#include <stdio.h>"), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, AlreadyPresentSystemHeaderIsNotDuplicatedByCanonicalFallback) {
#ifndef __linux__
  GTEST_SKIP() << "relies on the Linux-only <linux/time.h>";
#endif
  // struct timespec is reachable only through the .c file's own <linux/time.h>
  // - never through glibc's <time.h>. systemHeaderFor's climb deliberately
  // refuses to land on a kernel-uapi header (isKernelUapiHeader), so on its
  // own it would fall through to StdHeaders and add the canonical "time.h" -
  // a second, differently-spelled header for a type that already resolves,
  // and a real redefinition risk since the kernel and glibc definitions of a
  // shared-name type aren't guaranteed compatible (in fact <linux/time.h>
  // combined with glibc's own headers hits exactly that on this system, via
  // struct timeval rather than timespec - which is why this test stops at
  // the filter stage instead of running the full pipeline through verify's
  // compile check).
  writeRepoFile("box.h", "#include <linux/time.h>\n"
                         "struct Box { struct timespec ts; };\n");
  writeRepoFile("use.c", "#include <linux/time.h>\n"
                         "#include \"box.h\"\n"
                         "int use(struct Box *b) { return (int)b->ts.tv_sec; }\n");

  Filterer(configPath.string()).run();
  std::string out = readFile(filterDir / "use.c");

  EXPECT_NE(out.find("#include <linux/time.h>"), std::string::npos) << out;
  EXPECT_EQ(out.find("#include <time.h>"), std::string::npos)
      << "closure should not add a canonical substitute header for a type "
         "that already resolves through an already-kept header:\n"
      << out;
}

TEST_F(HeaderClosureTest, RejectedMacroDefinedFunctionStillPullsInItsDependencies) {
  // get() fails IfStmt >= 1, but its body is a macro expansion RemoveVisitor can't strip, so
  // it ships anyway and Box must still be inlined for the benchmark to compile.
  std::ofstream(configPath, std::ios::app) << "[Complexity Requirements]\nIfStmt = 1\n";
  writeRepoFile("box.h", "typedef struct { int n; } Box;\n");
  writeRepoFile("get.c", "#include \"box.h\"\n"
                         "#define GETTER(name) int name(int v) { Box b; b.n = v; return b.n; }\n"
                         "GETTER(get)\n"
                         "int keep(int v) { if (v) return 1; return 0; }\n");

  std::string out = runPipeline("get.c", "keep");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(filtered().find("typedef struct { int n; } Box;"), std::string::npos) << filtered();
  EXPECT_EQ(out.find("get(__VERIFIER"), std::string::npos) << "rejected get() harnessed:\n" << out;
}

TEST_F(HeaderClosureTest, LocalDeclsNamedLikeStdSymbolsAreInlinedNotSwappedForSystemHeaders) {
  // read() and the time field share names with <unistd.h>/<time.h> symbols but
  // are the project's own; swapping them for those headers leaves struct clock
  // half-defined and read() with a conflicting prototype.
  writeRepoFile("api.h", "struct clock { int time; };\n"
                         "int read(struct clock *c);\n");
  writeRepoFile("use.c", "#include \"api.h\"\n"
                         "int use(struct clock *c) { return read(c) + c->time; }\n");

  runPipeline("use.c", "use");

  EXPECT_NE(filtered().find("struct clock { int time; }"), std::string::npos) << filtered();
  EXPECT_NE(filtered().find("int read(struct clock *c);"), std::string::npos) << filtered();
  EXPECT_EQ(filtered().find("#include <unistd.h>"), std::string::npos) << filtered();
  EXPECT_EQ(filtered().find("#include <time.h>"), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, TypedefShimOfSystemTypeResolvesToTheSystemHeader) {
  // compat.h repeats <stddef.h>'s size_t typedef (legal C11). The shim must
  // resolve through the system redeclaration, never through its own path,
  // which under an include/ directory would spell a nonexistent <compat.h>.
  writeRepoFile("include/compat.h", "#include <stddef.h>\n"
                                    "typedef __SIZE_TYPE__ size_t;\n");
  writeRepoFile("src/count.c", "#include \"compat.h\"\n"
                               "int count(size_t n) { return (int)n; }\n");

  runPipeline("src/count.c", "count");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(filtered().find("#include <compat.h>"), std::string::npos) << filtered();
  EXPECT_NE(filtered().find("#include <stddef.h>"), std::string::npos) << filtered();
}

TEST_F(HeaderClosureTest, HeaderFunctionBodyIsNotInlinedAndPrototypeIsDroppedAfterHavocking) {
  // Negative, and the one deliberate exception to "full definitions
  // everywhere". The transform is intraprocedural: HavocCallsVisitor havocs
  // every call whose callee is declared in-file, so an inlined header body is
  // unreachable except through the generated harness, where it would only
  // inflate the benchmark and add a spurious harness target. A prototype gets
  // the desired behaviour with no dead code. This inverts when interprocedural
  // analysis lands.
  //
  // The prototype only needs to exist for HavocCallsVisitor's traversal, which
  // happens on the very first transform consumer; by the time MainGenConsumer
  // runs the call is already havocked away, so the leftover declaration has no
  // remaining reference and MainGenConsumer removes it too.
  writeRepoFile("dbl.h", "static inline int hdr_double(int x) { return x * 2; }\n");
  writeRepoFile("call.c", "#include \"dbl.h\"\n"
                          "int twice(int n) { return hdr_double(n); }\n");

  std::string out = runPipeline("call.c", "twice");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_EQ(out.find("return x * 2;"), std::string::npos) << "header body was inlined:\n" << out;
  // Filter's closure inlines the prototype so transform can see it...
  EXPECT_NE(filtered().find("int hdr_double(int x);"), std::string::npos) << filtered();
  // ...but nothing calls it any more once transform havocks the call, so it
  // must not survive into the finished benchmark.
  EXPECT_EQ(out.find("hdr_double"), std::string::npos) << out;
  EXPECT_NE(out.find("__VERIFIER_nondet_int()"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, UnreferencedHeaderDeclarationIsNotInlined) {
  // Negative: the roots actually bound the closure. Inlining a whole header
  // would compile just as well, so nothing but this test distinguishes a real
  // closure from a copy-the-header shortcut.
  writeRepoFile("wide.h", "struct Used { int a; };\n"
                          "struct Unused { int b; };\n"
                          "#define UNUSED_LIMIT 99\n");
  writeRepoFile("narrow.c", "#include \"wide.h\"\n"
                            "int get(struct Used *u) { return u->a; }\n");

  std::string out = runPipeline("narrow.c", "get");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  EXPECT_NE(out.find("struct Used { int a; };"), std::string::npos) << out;
  EXPECT_EQ(out.find("struct Unused"), std::string::npos) << out;
  EXPECT_EQ(out.find("UNUSED_LIMIT"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, RejectedFunctionBodyIsNotARoot) {
  // Roots are surviving bodies plus all kept signatures. A function the filter
  // rejected has its body replaced with ';', so a type used only inside that
  // body is dead — but its *signature* types stay live, because RemoveVisitor
  // deliberately leaves signatures for transform to read return types from.
  std::ofstream(configPath, std::ios::app) << "IfStmt = 1\n";
  writeRepoFile("shapes.h", "struct Kept { int a; };\n"
                            "struct BodyOnly { int b; };\n");
  writeRepoFile("gate.c", "#include \"shapes.h\"\n"
                          // No if statement: rejected, body stripped to ';'.
                          "int plain(struct Kept *k) {\n"
                          "  struct BodyOnly local;\n"
                          "  local.b = k->a;\n"
                          "  return local.b;\n"
                          "}\n"
                          // Has an if: survives, so it keeps the harness alive.
                          "int branchy(struct Kept *k) { if (k->a > 0) return 1; return 0; }\n");

  std::string out = runPipeline("gate.c", "branchy");

  ASSERT_GE(benchmarks(), 1) << "benchmark discarded; filtered output was:\n" << filtered();
  // Signature type of the rejected function: still inlined.
  EXPECT_NE(out.find("struct Kept { int a; };"), std::string::npos) << out;
  // Reached only from the stripped body: not a root, so not inlined.
  EXPECT_EQ(out.find("struct BodyOnly"), std::string::npos) << out;
}

TEST_F(HeaderClosureTest, FeatureTestMacroFromLocalHeaderPrecedesSystemIncludes) {
  writeRepoFile("config.h", "#define _GNU_SOURCE 1\n");
  writeRepoFile("cwd.c", "#include \"config.h\"\n"
                         "#include <unistd.h>\n"
                         "#include <stdlib.h>\n"
                         "int cwd_len(int extra) {\n"
                         "  char *d = get_current_dir_name();\n"
                         "  int n = d ? d[0] : 0;\n"
                         "  free(d);\n"
                         "  return n + extra;\n"
                         "}\n");

  std::string out = runPipeline("cwd.c", "cwd_len");

  ASSERT_FALSE(out.empty()) << "benchmark was discarded; filtered source:\n" << filtered();
  size_t define = out.find("#define _GNU_SOURCE 1");
  ASSERT_NE(define, std::string::npos) << out;
  EXPECT_LT(define, out.find("#include")) << out;
}

TEST_F(HeaderClosureTest, GeneratedTextGoesBelowTheFilesOwnFeatureTestMacros) {
  writeRepoFile("limits.h", "#define LIMIT 8\n");
  writeRepoFile("own.c", "#ifndef _GNU_SOURCE\n"
                         "#define _GNU_SOURCE\n"
                         "#endif\n"
                         "#include \"limits.h\"\n"
                         "#include <unistd.h>\n"
                         "#include <stdlib.h>\n"
                         "int cwd_len(int extra) {\n"
                         "  char *d = get_current_dir_name();\n"
                         "  int n = d ? d[0] : LIMIT;\n"
                         "  free(d);\n"
                         "  return n + extra;\n"
                         "}\n");

  std::string out = runPipeline("own.c", "cwd_len");

  ASSERT_FALSE(out.empty()) << "benchmark was discarded; filtered source:\n" << filtered();
  EXPECT_LT(out.find("#define _GNU_SOURCE"), out.find("#include")) << out;
  EXPECT_LT(out.find("#endif"), out.find("#define LIMIT 8")) << out;
}
