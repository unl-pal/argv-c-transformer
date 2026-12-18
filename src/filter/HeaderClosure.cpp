// SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
//
// SPDX-License-Identifier: Apache-2.0

#include "HeaderClosure.hpp"
#include "BodyStrip.hpp"
#include "DebugLog.hpp"
#include "FeatureMacros.hpp"
#include "StdHeaders.hpp"

#include <algorithm>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclBase.h>
#include <clang/AST/Expr.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Type.h>
#include <clang/AST/TypeLoc.h>
#include <clang/Basic/FileEntry.h>
#include <clang/Lex/Lexer.h>
#include <clang/Lex/MacroInfo.h>
#include <cctype>
#include <deque>
#include <llvm/Support/Casting.h>
#include <llvm/Support/Path.h>
#include <optional>
#include <unordered_set>

// ---------------------------------------------------------------------------
// Declaration collecting and helpers
// ---------------------------------------------------------------------------
namespace {

/** @brief True if `loc` sits in a real file that is neither the main file nor a system header. */
bool isLocalHeaderLoc(const clang::SourceManager &mgr, clang::SourceLocation loc) {
  if (loc.isInvalid()) return false;
  clang::SourceLocation fileLoc = mgr.getFileLoc(loc);
  if (fileLoc.isInvalid() || mgr.isInMainFile(fileLoc) || mgr.isInSystemHeader(fileLoc))
    return false;
  clang::FileID id = mgr.getFileID(fileLoc);
  return id.isValid() && mgr.getFileEntryRefForID(id).has_value();
}

/**
 * @brief Walks the AST roots, collecting declarations that live in project-local
 * headers (to inline) and ones that live in system headers (to #include).
 */
class ClosureCollector : public clang::RecursiveASTVisitor<ClosureCollector> {
public:
  explicit ClosureCollector(clang::ASTContext &context) : _Mgr(context.getSourceManager()) {}

  bool VisitTypeLoc(clang::TypeLoc typeLoc) {
    addType(typeLoc.getType());
    return true;
  }
  bool VisitExpr(clang::Expr *expr) {
    addType(expr->getType());
    return true;
  }
  bool VisitDeclRefExpr(clang::DeclRefExpr *expr) {
    addDecl(expr->getDecl());
    return true;
  }
  bool VisitMemberExpr(clang::MemberExpr *expr) {
    addDecl(expr->getMemberDecl());
    return true;
  }
  bool VisitCallExpr(clang::CallExpr *expr) {
    addDecl(expr->getCalleeDecl());
    return true;
  }
  bool VisitDeclStmt(clang::DeclStmt *stmt) {
    for (clang::Decl *decl : stmt->decls())
      addDecl(decl);
    return true;
  }

  /// declarations to inline
  const std::vector<const clang::Decl *> &needed() const { return _Needed; }
  /// system header declarations, needing an #include.
  const std::vector<const clang::Decl *> &fromSystem() const { return _FromSystem; }

  void addDecl(const clang::Decl *decl) {
    if (!decl) return;

    // get a record's actual definition
    if (const auto *record = llvm::dyn_cast<clang::RecordDecl>(decl))
      if (const clang::RecordDecl *def = record->getDefinition()) decl = def;
    if (const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl)) decl = firstWritten(func);

    if (!_SeenDecls.insert(decl).second) return;

    if (isLocalHeaderLoc(_Mgr, decl->getLocation())) {
      if (const clang::Decl *system = systemRedecl(decl)) { // local shim of a system typedef
        _FromSystem.push_back(system);
        return;
      }
      _Needed.push_back(decl);
    } else if (_Mgr.isInSystemHeader(_Mgr.getFileLoc(decl->getLocation()))) {
      _FromSystem.push_back(decl);
      return;
    }

    recurse(decl);
  }

private:
  /** @brief The earliest written declaration of @p func; a library builtin's canonical one is
   * clang's implicit declaration, whose range is only the name. */
  const clang::FunctionDecl *firstWritten(const clang::FunctionDecl *func) const {
    const clang::FunctionDecl *first = func->getCanonicalDecl();
    for (const clang::FunctionDecl *redecl : func->redecls())
      if (!redecl->isImplicit() &&
          (first->isImplicit() ||
           _Mgr.isBeforeInTranslationUnit(redecl->getLocation(), first->getLocation())))
        first = redecl;
    return first;
  }

  /** @brief A system-header redeclaration of typedef `decl`, or null if it has none. */
  const clang::Decl *systemRedecl(const clang::Decl *decl) const {
    if (!llvm::isa<clang::TypedefNameDecl>(decl)) return nullptr;
    for (const clang::Decl *redecl : decl->redecls())
      if (_Mgr.isInSystemHeader(_Mgr.getFileLoc(redecl->getLocation()))) return redecl;
    return nullptr;
  }

  void recurse(const clang::Decl *decl) {
    if (const auto *typedefDecl = llvm::dyn_cast<clang::TypedefNameDecl>(decl)) {
      addType(typedefDecl->getUnderlyingType());
      addTypeLoc(typedefDecl->getTypeSourceInfo());
    } else if (const auto *record = llvm::dyn_cast<clang::RecordDecl>(decl)) {
      for (const clang::FieldDecl *field : record->fields()) {
        addType(field->getType());
        addTypeLoc(field->getTypeSourceInfo());
      }
    } else if (const auto *enumDecl = llvm::dyn_cast<clang::EnumDecl>(decl)) {
      for (const clang::EnumConstantDecl *constant : enumDecl->enumerators())
        if (const clang::Expr *init = constant->getInitExpr())
          TraverseStmt(const_cast<clang::Expr *>(init));
    } else if (const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl)) {
      // prototype only because we don't re-emit the body
      addType(func->getReturnType());
      for (const clang::ParmVarDecl *parm : func->parameters()) {
        addType(parm->getOriginalType());
        addTypeLoc(parm->getTypeSourceInfo());
      }
    } else if (const auto *var = llvm::dyn_cast<clang::VarDecl>(decl)) {
      addType(var->getType());
      addTypeLoc(var->getTypeSourceInfo());
      if (const clang::Expr *init = var->getInit()) TraverseStmt(const_cast<clang::Expr *>(init));
    } else if (const auto *field = llvm::dyn_cast<clang::FieldDecl>(decl)) {
      addDecl(field->getParent());
      addType(field->getType());
    } else if (const auto *constant = llvm::dyn_cast<clang::EnumConstantDecl>(decl)) {
      addDecl(llvm::dyn_cast<clang::Decl>(constant->getDeclContext()));
    }
  }

  /** @brief Visits a declarator's written type, reaching what its `QualType` folds away (an
   * enumerator or sizeof in an array bound). */
  void addTypeLoc(const clang::TypeSourceInfo *info) {
    if (info) TraverseTypeLoc(info->getTypeLoc());
  }

  void addType(clang::QualType type) {
    if (type.isNull()) return;
    const clang::Type *ptr = type.getTypePtrOrNull();
    if (!ptr || !_SeenTypes.insert(ptr).second) return;

    // Typedefs need to be checked before records because either is gettable but a typedef
    // can recurse into a record, and otherwise we'd lose the typedef identifier
    if (const auto *typedefType = ptr->getAs<clang::TypedefType>()) {
      addDecl(typedefType->getDecl());
      return;
    }
    if (const auto *recordType = ptr->getAs<clang::RecordType>()) {
      addDecl(recordType->getDecl());
      return;
    }
    if (const auto *enumType = ptr->getAs<clang::EnumType>()) {
      addDecl(enumType->getDecl());
      return;
    }
    if (ptr->isAnyPointerType()) {
      addType(ptr->getPointeeType());
      return;
    }
    if (const clang::ArrayType *arrayType = ptr->getAsArrayTypeUnsafe()) {
      addType(arrayType->getElementType());
      return;
    }
    if (const auto *protoType = ptr->getAs<clang::FunctionProtoType>()) {
      addType(protoType->getReturnType());
      for (clang::QualType param : protoType->getParamTypes())
        addType(param);
      return;
    }
    if (const auto *funcType = ptr->getAs<clang::FunctionType>())
      addType(funcType->getReturnType());
  }

  clang::SourceManager &_Mgr;
  std::unordered_set<const clang::Decl *> _SeenDecls;
  std::unordered_set<const clang::Type *> _SeenTypes;
  std::vector<const clang::Decl *> _Needed;
  std::vector<const clang::Decl *> _FromSystem;
}; // ClosureCollector

/** @brief One declaration rendered to text, keyed by its span for ordering and overlap checks. */
struct EmittedDecl {
  clang::SourceLocation begin;
  clang::SourceLocation end;
  std::string text;
};

/**
 * @brief Location just past the `;` that ends the declaration whose text ends at `end`, raw-lexing
 * so a macro spelled there (`} PACKED;`) is kept as written. Invalid if none is found before the
 * enclosing scope closes.
 */
clang::SourceLocation findDeclTerminator(clang::SourceLocation end, const clang::SourceManager &mgr,
                                         const clang::LangOptions &langOpts) {
  std::pair<clang::FileID, unsigned> loc = mgr.getDecomposedLoc(end);
  bool invalid = false;
  llvm::StringRef buffer = mgr.getBufferData(loc.first, &invalid);
  if (invalid) return {};
  clang::Lexer lexer(mgr.getLocForStartOfFile(loc.first), langOpts, buffer.begin(),
                     buffer.data() + loc.second, buffer.end());
  int depth = 0;
  clang::Token tok;
  while (true) {
    lexer.LexFromRawLexer(tok);
    switch (tok.getKind()) {
    case clang::tok::eof:
      return {};
    case clang::tok::l_paren:
    case clang::tok::l_square:
    case clang::tok::l_brace:
      ++depth;
      break;
    case clang::tok::r_paren:
    case clang::tok::r_square:
    case clang::tok::r_brace:
      if (--depth < 0) return {};
      break;
    case clang::tok::semi:
      if (depth == 0) return tok.getEndLoc();
      break;
    default:
      break;
    }
  }
}

/**
 * @brief Renders one declaration as EmittedDecl
 */
std::optional<EmittedDecl> renderDecl(const clang::Decl *decl, const clang::SourceManager &mgr,
                                      const clang::LangOptions &langOpts) {
  clang::SourceRange range = decl->getSourceRange();
  const auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
  bool isDefinition = func && func->doesThisDeclarationHaveABody() && func->getBody();
  if (isDefinition)
    // remove body
    range.setEnd(func->getBody()->getBeginLoc().getLocWithOffset(-1));

  // makeFileCharRange resolves macro locations, so a declaration produced by a macro is emitted
  // as the invocation that produced it
  clang::CharSourceRange chars =
      clang::Lexer::makeFileCharRange(isDefinition ? clang::CharSourceRange::getCharRange(range)
                                                   : clang::CharSourceRange::getTokenRange(range),
                                      mgr, langOpts);
  if (chars.isInvalid()) return std::nullopt;

  // Attributes after a record's `}` or a declarator lie outside the decl's range but change its
  // layout or meaning
  if (!isDefinition && decl->getDeclContext()->isFileContext())
    if (clang::SourceLocation semi = findDeclTerminator(chars.getEnd(), mgr, langOpts);
        semi.isValid())
      chars.setEnd(semi);

  bool invalid = false;
  llvm::StringRef text = clang::Lexer::getSourceText(chars, mgr, langOpts, &invalid);
  if (invalid || text.trim().empty()) return std::nullopt;

  std::string body = text.str();

  size_t firstChar = body.find_first_not_of(" \t\r\n");
  // remove whitespace
  if (firstChar != std::string::npos) body.erase(0, firstChar);
  // Trailing ';' is outside every one of these declarations' source ranges.
  size_t lastChar = body.find_last_not_of(" \t\r\n");
  if (lastChar != std::string::npos) body.erase(lastChar + 1);
  if (body.empty()) return std::nullopt;
  if (body.back() != ';') body += ";";

  EmittedDecl emitted;
  emitted.begin = chars.getBegin();
  emitted.end = chars.getEnd();
  emitted.text = body;
  return emitted;
}

/**
 * @brief True if `spelling` names a Linux kernel UAPI header (`linux/...`,
 * `asm/...`, `asm-generic/...`)
 */
bool isKernelUapiHeader(llvm::StringRef spelling) {
  return spelling.starts_with("linux/") || spelling.starts_with("asm/") ||
         spelling.starts_with("asm-generic/");
}

/**
 * @brief True if `spelling` must never be written as an #include: a `bits/`
 * fragment, a `__`-prefixed compiler internal, or a kernel UAPI header (which
 * conflicts with glibc's userspace headers).
 */
bool isPrivateHeader(llvm::StringRef spelling) {
  return spelling.starts_with("bits/") || spelling.contains("/bits/") ||
         llvm::StringRef(llvm::sys::path::filename(spelling)).starts_with("__") ||
         isKernelUapiHeader(spelling);
}

/**
 * @brief Climbs the recorded #include chain from a declaration's (possibly
 * deeply-nested) file back up to the outermost non-private angled system
 * include a normal source file would write to reach it.
 */
std::optional<std::string> climbToPublicHeader(const clang::Decl *decl,
                                               const clang::SourceManager &mgr,
                                               const HeaderClosureState &state) {
  clang::OptionalFileEntryRef file =
      mgr.getFileEntryRefForID(mgr.getFileID(mgr.getFileLoc(decl->getLocation())));
  if (!file) return std::nullopt;

  const clang::FileEntry *current = &file->getFileEntry();
  std::optional<std::string> best;
  // Bound the climb generously; a real #include nesting is never this deep,
  // so this only guards against an unexpected cycle in the recorded state.
  for (int hop = 0; hop < 64; ++hop) {
    auto it = state.includedFrom.find(current);
    if (it == state.includedFrom.end() || !it->second.isSystem) break;
    if (it->second.isAngled && !isPrivateHeader(it->second.spelling)) best = it->second.spelling;
    if (!it->second.parent) break;
    current = it->second.parent;
  }
  return best;
}

/**
 * @brief True if `decl` already resolves through a header we're keeping verbatim.
 *
 * protects against redefinition errors
 */
bool alreadyResolvable(const clang::Decl *decl, const clang::SourceManager &mgr,
                       const HeaderClosureState &state, const std::set<std::string> &kept) {
  clang::OptionalFileEntryRef file =
      mgr.getFileEntryRefForID(mgr.getFileID(mgr.getFileLoc(decl->getLocation())));
  if (!file) return false;

  const clang::FileEntry *current = &file->getFileEntry();
  for (int hop = 0; hop < 64; ++hop) {
    auto it = state.includedFrom.find(current);
    if (it == state.includedFrom.end()) break;
    if (kept.count(it->second.spelling)) return true;
    if (!it->second.parent) break;
    current = it->second.parent;
  }
  return false;
}

/**
 * @brief Gets the `#include <...>` that supplies a declaration reached in a system header.
 */
std::optional<std::string> systemHeaderFor(const clang::Decl *decl, const clang::SourceManager &mgr,
                                           const HeaderClosureState &state) {
  if (std::optional<std::string> climbed = climbToPublicHeader(decl, mgr, state)) return climbed;

  llvm::StringRef path = mgr.getFilename(mgr.getFileLoc(decl->getLocation()));
  if (!path.empty()) {
    // by convention most std/sys headers live under some include/ subdir
    size_t marker = path.rfind("include/");
    llvm::StringRef spelling = marker == llvm::StringRef::npos ? path : path.drop_front(marker + 8);
    // exceptions for sys, arpa, and netinet because e.g sys/types.h is a valid/portable include
    bool topLevel = !spelling.contains('/') || spelling.starts_with("sys/") ||
                    spelling.starts_with("arpa/") || spelling.starts_with("netinet/");
    if (topLevel && !spelling.empty() && !isPrivateHeader(spelling)) return spelling.str();
  }

  // fallback to the hardcoded map of known std headers
  const auto *named = llvm::dyn_cast<clang::NamedDecl>(decl);
  if (named) {
    auto it = StdHeaders.find(named->getNameAsString());
    if (it != StdHeaders.end()) return it->second;
  }
  return std::nullopt;
}

/** @brief Appends every identifier appearing in `text` to `out`.
 *
 *  This helper supports macro closure in local headers by re-lexing declarations that may have
 *  nested macros.
 */
void collectIdentifiers(llvm::StringRef text, std::vector<std::string> &out) {
  size_t i = 0;
  while (i < text.size()) {
    char c = text[i];
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t start = i;
      while (i < text.size() &&
             (std::isalnum(static_cast<unsigned char>(text[i])) || text[i] == '_'))
        ++i;
      out.push_back(text.substr(start, i - start).str());
    } else {
      ++i;
    }
  }
}

} // namespace

// ---------------------------------------------------------------------------
// LocalHeaderPP
// ---------------------------------------------------------------------------

LocalHeaderPP::LocalHeaderPP(clang::SourceManager &SM, const clang::LangOptions &langOpts,
                             clang::Rewriter &rewriter, std::shared_ptr<HeaderClosureState> state)
    : _Mgr(SM), _LangOpts(langOpts), _Rewriter(rewriter), _State(state) {}

void LocalHeaderPP::InclusionDirective(clang::SourceLocation HashLoc, const clang::Token &,
                                       llvm::StringRef FileName, bool IsAngled,
                                       clang::CharSourceRange FilenameRange,
                                       clang::OptionalFileEntryRef File, llvm::StringRef,
                                       llvm::StringRef, const clang::Module *, bool,
                                       clang::SrcMgr::CharacteristicKind FileType) {
  // Record how every included file was reached. Only use the first
  // occurrence of an include
  if (File) {
    clang::OptionalFileEntryRef parent = _Mgr.getFileEntryRefForID(_Mgr.getFileID(HashLoc));
    _State->includedFrom.try_emplace(&File->getFileEntry(),
                                     IncludeInfo{FileName.str(), IsAngled,
                                                 FileType != clang::SrcMgr::C_User,
                                                 parent ? &parent->getFileEntry() : nullptr});
  }

  // A quoted include is project-local by convention regardless of FileType.
  bool localTarget = !IsAngled || FileType == clang::SrcMgr::C_User;

  if (_Mgr.isInMainFile(HashLoc)) {
    if (!localTarget) {
      // add these includes to the closure in cases a def/decl needs them
      _State->systemIncludes.insert(FileName.str());
      return;
    }
    debugLog(3, "[filter] inlining project-local include: " + FileName.str());
    _State->strippedLocalInclude = true;
    _Rewriter.RemoveText(clang::CharSourceRange::getCharRange(HashLoc, FilenameRange.getEnd()));
    return;
  }

  // A system include written inside a project-local header. Re-emitting it is
  // over-inclusive but never wrong, except for compiler intrinsics, which verifiers can't parse;
  // those come back only when a needed decl is declared there
  if (!localTarget && isLocalHeaderLoc(_Mgr, HashLoc) && !FileName.ends_with("intrin.h"))
    _State->systemIncludes.insert(FileName.str());
}

void LocalHeaderPP::MacroDefined(const clang::Token &MacroNameTok,
                                 const clang::MacroDirective *MD) {
  const clang::MacroInfo *info = MD ? MD->getMacroInfo() : nullptr;
  if (!info || info->isBuiltinMacro()) return;
  clang::SourceLocation defLoc = info->getDefinitionLoc();
  if (!isLocalHeaderLoc(_Mgr, defLoc)) return;

  clang::CharSourceRange range =
      clang::CharSourceRange::getTokenRange(defLoc, info->getDefinitionEndLoc());
  bool invalid = false;
  llvm::StringRef text = clang::Lexer::getSourceText(range, _Mgr, _LangOpts, &invalid);
  if (invalid || text.empty()) return;

  const clang::IdentifierInfo *id = MacroNameTok.getIdentifierInfo();
  if (!id) return;

  MacroRecord record;
  record.text = "#define " + text.str();
  record.order = defLoc;
  _State->localMacros[id->getName().str()] = std::move(record);
}

void LocalHeaderPP::MacroExpands(const clang::Token &MacroNameTok, const clang::MacroDefinition &MD,
                                 clang::SourceRange Range, const clang::MacroArgs *) {
  recordUse(MacroNameTok, MD, Range.getBegin());
}

void LocalHeaderPP::Ifdef(clang::SourceLocation Loc, const clang::Token &MacroNameTok,
                          const clang::MacroDefinition &MD) {
  recordUse(MacroNameTok, MD, Loc);
}

void LocalHeaderPP::Ifndef(clang::SourceLocation Loc, const clang::Token &MacroNameTok,
                           const clang::MacroDefinition &MD) {
  recordUse(MacroNameTok, MD, Loc);
}

void LocalHeaderPP::Defined(const clang::Token &MacroNameTok, const clang::MacroDefinition &MD,
                            clang::SourceRange Range) {
  recordUse(MacroNameTok, MD, Range.getBegin());
}

void LocalHeaderPP::recordUse(const clang::Token &MacroNameTok, const clang::MacroDefinition &MD,
                              clang::SourceLocation loc) {
  const clang::IdentifierInfo *id = MacroNameTok.getIdentifierInfo();
  const clang::MacroInfo *info = MD.getMacroInfo();
  if (!id || !info || !isLocalHeaderLoc(_Mgr, info->getDefinitionLoc())) return;

  clang::SourceLocation expansion = _Mgr.getExpansionLoc(loc);
  if (!expansion.isValid() || !_Mgr.isInMainFile(expansion)) return;
  _State->macroUses.emplace_back(id->getName().str(), expansion);
}

// ---------------------------------------------------------------------------
// HeaderClosureConsumer
// ---------------------------------------------------------------------------

HeaderClosureConsumer::HeaderClosureConsumer(clang::Rewriter &rewriter,
                                             std::shared_ptr<std::vector<std::string>> toRemove,
                                             std::shared_ptr<HeaderClosureState> state)
    : _Rewriter(rewriter), _ToRemove(toRemove), _State(state) {}

void HeaderClosureConsumer::HandleTranslationUnit(clang::ASTContext &context) {
  // No local include means nothing was deleted, so there is nothing to inline.
  if (!_State->strippedLocalInclude) return;

  clang::SourceManager &mgr = context.getSourceManager();
  const clang::LangOptions &langOpts = context.getLangOpts();
  std::set<std::string> rejected(_ToRemove->begin(), _ToRemove->end());

  // --- roots --------------------------------------------------------------
  // Traverse roots and collect decls: Surviving function bodies, signatures, and
  // main-file declarations
  ClosureCollector collector(context);
  std::vector<std::pair<unsigned, unsigned>> rejectedBodies;
  for (clang::Decl *decl : context.getTranslationUnitDecl()->decls()) {
    if (!mgr.isInMainFile(mgr.getFileLoc(decl->getLocation()))) continue;
    auto *func = llvm::dyn_cast<clang::FunctionDecl>(decl);
    if (!func) {
      collector.TraverseDecl(decl);
      continue;
    }
    collector.addDecl(func);
    if (!func->doesThisDeclarationHaveABody() || !func->getBody()) continue;
    // RemoveVisitor can't strip a macro-expanded body, so a rejected one still ships and needs its
    // deps
    if (!rejected.count(func->getNameAsString()) || bodyIsMacroExpanded(func)) {
      collector.TraverseStmt(func->getBody());
      continue;
    }
    // otherwise, don't traverse and remember its file range
    clang::SourceRange body = func->getBody()->getSourceRange();
    if (mgr.isInMainFile(body.getBegin()) && mgr.isInMainFile(body.getEnd()))
      rejectedBodies.emplace_back(mgr.getFileOffset(body.getBegin()),
                                  mgr.getFileOffset(body.getEnd()));
  }

  // --- declaration closure ------------------------------------------------
  std::vector<EmittedDecl> emitted;
  std::set<std::string> forwardDecls;
  for (const clang::Decl *decl : collector.needed()) {
    std::optional<EmittedDecl> rendered = renderDecl(decl, mgr, langOpts);
    if (!rendered) {
      const auto *named = llvm::dyn_cast<clang::NamedDecl>(decl);
      debugLog(1, "[filter] closure could not render declaration: " +
                      (named ? named->getNameAsString() : std::string("<unnamed>")));
      continue;
    }
    emitted.push_back(std::move(*rendered));

    // Emit forward decls for any record to protect against cyclic/mutual references
    if (const auto *record = llvm::dyn_cast<clang::RecordDecl>(decl))
      if (!record->getName().empty())
        forwardDecls.insert(std::string(record->getKindName()) + " " + record->getName().str() +
                            ";");
  }

  // translation-unit order, not raw offsets: a nested header's offsets follow its parent's whole
  // buffer. Ties (overlapping decls over one range) put the wider span first.
  std::sort(emitted.begin(), emitted.end(), [&mgr](const EmittedDecl &a, const EmittedDecl &b) {
    if (a.begin != b.begin) return mgr.isBeforeInTranslationUnit(a.begin, b.begin);
    return mgr.isBeforeInTranslationUnit(b.end, a.end);
  });

  std::string declText;
  clang::SourceLocation lastRange;
  for (const EmittedDecl &decl : emitted) {
    // A "typedef struct { ... } X;" yields both a RecordDecl and a TypedefDecl
    // skip a typedef if its record was already emitted
    if (lastRange.isValid() && mgr.isBeforeInTranslationUnit(decl.begin, lastRange)) continue;
    lastRange = decl.end;
    declText += decl.text + "\n";
  }

  // --- macro closure ------------------------------------------------------
  // we need to follow transitive macro references so we use a worklist and visited set
  std::deque<std::string> pending;
  std::set<std::string> neededMacros;
  auto require = [&](const std::string &name) {
    // if not local header Macro or already in needed skip
    if (!_State->localMacros.count(name) || !neededMacros.insert(name).second) return;
    pending.push_back(name);
  };

  // validate macro uses aren't in bodies that are being removed
  for (const std::pair<std::string, clang::SourceLocation> &use : _State->macroUses) {
    if (!mgr.isInMainFile(use.second)) continue;
    unsigned offset = mgr.getFileOffset(use.second);
    bool inRejected = false;
    for (const std::pair<unsigned, unsigned> &body : rejectedBodies)
      if (offset >= body.first && offset <= body.second) inRejected = true;
    if (!inRejected) require(use.first); // add to pending
  }

  // check emitted declaration for macro references
  std::vector<std::string> identifiers;
  collectIdentifiers(declText, identifiers); // put macros in identifiers
  for (const std::string &name : identifiers)
    require(name);
  while (!pending.empty()) { // follow nested references
    std::string name = pending.front();
    pending.pop_front();
    identifiers.clear();
    collectIdentifiers(_State->localMacros.at(name).text, identifiers);
    for (const std::string &nested : identifiers)
      require(nested);
  }

  std::vector<const MacroRecord *> macros;
  for (const std::string &name : neededMacros)
    if (!isFeatureTestMacro(name)) macros.push_back(&_State->localMacros.at(name));
  std::sort(macros.begin(), macros.end(), [&mgr](const MacroRecord *a, const MacroRecord *b) {
    return mgr.isBeforeInTranslationUnit(a->order, b->order);
  });

  // --- system headers the closure still needs -----------------------------
  std::set<std::string> includes = _State->systemIncludes;
  for (const clang::Decl *decl : collector.fromSystem()) {
    if (alreadyResolvable(decl, mgr, *_State, includes)) continue;
    std::optional<std::string> header = systemHeaderFor(decl, mgr, *_State);
    if (header) {
      includes.insert(*header);
      continue;
    }
    const auto *named = llvm::dyn_cast<clang::NamedDecl>(decl);
    debugLog(1, "[filter] closure could not map to an includable header: " +
                    (named ? named->getNameAsString() : std::string("<unnamed>")));
  }

  // --- emit ---------------------------------------------------------------
  std::string block;
  for (const auto &[name, macro] : _State->localMacros) // must precede every system include
    if (isFeatureTestMacro(name)) block += macro.text + "\n";
  for (const std::string &header : includes)
    block += "#include <" + header + ">\n";
  for (const MacroRecord *macro : macros)
    block += macro->text + "\n";
  for (const std::string &fwd : forwardDecls)
    block += fwd + "\n";
  block += declText;

  if (block.empty()) return;

  debugLog(2, "[filter] header closure: " + std::to_string(includes.size()) + " include(s), " +
                  std::to_string(macros.size()) + " macro(s), " + std::to_string(emitted.size()) +
                  " declaration(s)");
  _Rewriter.InsertTextBefore(topInsertLoc(mgr), block + "\n");
}
