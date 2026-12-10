// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModuleDefaults.h"

#include "clang/AST/ASTContext.h"
#include "clang/AST/Attr.h"
#include "clang/AST/Decl.h"
#include "clang/AST/DeclBase.h"
#include "clang/Basic/Diagnostic.h"
#include "clang/Basic/DiagnosticSema.h"
#include "clang/Basic/FileManager.h"
#include "clang/Basic/LangOptions.h"
#include "clang/Basic/SourceManager.h"
#include "clang/Frontend/FrontendDiagnostic.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/StringExtras.h"
#include "llvm/Support/MemoryBuffer.h"
#include "llvm/Support/Path.h"
#include "llvm/Support/TimeProfiler.h"
#include "llvm/Support/VirtualFileSystem.h"
#include "llvm/Support/raw_ostream.h"

namespace clang::AutoRTFM {

namespace {

// Whether the host spells paths the way Windows does. The paths in a defaults
// file and the filenames the compiler reports both come from the host
// filesystem, so this is the property that decides whether a case difference
// between an #include and a directory entry should still match, and whether a
// path can open with a UNC root.
constexpr bool bWindowsPaths =
    llvm::sys::path::is_style_windows(llvm::sys::path::Style::native);

bool IsSeparator(char C) { return C == '/' || C == '\\'; }

// The mode spellings a defaults file uses. They are the autortfm_mode names with
// the `autortfm_mode_` prefix dropped, so a file reads as a list of modes rather
// than a list of enum constants.
std::optional<autortfm_mode> ParseMode(llvm::StringRef Text) {
  if (Text == "enable") {
    return autortfm_mode_enable;
  }
  if (Text == "disable") {
    return autortfm_mode_disable;
  }
  if (Text == "infer") {
    return autortfm_mode_infer;
  }
  if (Text == "open") {
    return autortfm_mode_open;
  }
  if (Text == "internal") {
    return autortfm_mode_internal;
  }
  return std::nullopt;
}

// Splits the leading root off `In`, returning the root and setting `Rest` to
// what follows it. A drive letter, a UNC prefix, a leading separator and a bare
// relative path are the shapes that occur here. UnrealBuildTool writes a path
// relative to the compiler's working directory, or an absolute virtual path
// such as `Z:/UEVFS/Root/...` when Unreal Build Accelerator's virtual
// filesystem is in use, and a filename recorded in a precompiled header is
// absolute in the host filesystem's own spelling. The root matters because a
// `..` must not be allowed to collapse past it, and because two roots that
// differ must not normalize to the same thing.
llvm::StringRef SplitRoot(llvm::StringRef In, llvm::StringRef& Rest) {
  // A UNC path keeps both of its leading separators, so that `//server/share`
  // cannot collide with a local `/server/share`. Only Windows spells paths this
  // way, and elsewhere a doubled separator is just a redundant one.
  if (bWindowsPaths && In.size() >= 2 && IsSeparator(In[0]) &&
      IsSeparator(In[1])) {
    Rest = In.substr(2);
    return In.substr(0, 2);
  }
  if (In.size() >= 2 && In[1] == ':' && llvm::isAlpha(In[0])) {
    Rest = In.substr(2);
    if (!Rest.empty() && IsSeparator(Rest.front())) {
      Rest = Rest.drop_front();
      return In.substr(0, 3);
    }
    return In.substr(0, 2);
  }
  if (!In.empty() && IsSeparator(In.front())) {
    Rest = In.drop_front();
    return In.substr(0, 1);
  }
  Rest = In;
  return llvm::StringRef();
}

}  // namespace

void NormalizePath(llvm::StringRef In, llvm::StringRef WorkingDirectory,
                   llvm::SmallVectorImpl<char>& Out) {
  Out.clear();

  llvm::StringRef Rest;
  llvm::StringRef Root = SplitRoot(In, Rest);

  // A relative path is resolved against the compiler's working directory first,
  // which is what makes the rest of the match independent of how the path was
  // spelled. This mirrors FileManager::makeAbsolutePath, so a filename that
  // arrived already absolute agrees with one that did not.
  llvm::SmallString<512> Resolved;
  if (Root.empty() && !WorkingDirectory.empty()) {
    Resolved = WorkingDirectory;
    if (!IsSeparator(Resolved.back())) {
      Resolved.push_back('/');
    }
    Resolved.append(In);
    In = Resolved;
    Root = SplitRoot(In, Rest);
  }

  const bool bHasRoot = !Root.empty();

  // Every component that survives, in order. A `..` pops the previous one, so
  // UnrealBuildTool's `../Intermediate/...` spelling collapses against the
  // working directory it was resolved against. Where there is nothing to pop, a
  // `..` either falls off a rooted path or is kept on a path that stayed
  // relative because no working directory was available.
  llvm::SmallVector<llvm::StringRef, 24> Components;
  while (!Rest.empty()) {
    size_t End = 0;
    while (End < Rest.size() && !IsSeparator(Rest[End])) {
      ++End;
    }
    const llvm::StringRef Component = Rest.substr(0, End);
    Rest = Rest.substr(End);
    while (!Rest.empty() && IsSeparator(Rest.front())) {
      Rest = Rest.drop_front();
    }

    if (Component.empty() || Component == ".") {
      continue;
    }
    if (Component == "..") {
      if (!Components.empty() && Components.back() != "..") {
        Components.pop_back();
      } else if (!bHasRoot) {
        Components.push_back(Component);
      }
      continue;
    }
    Components.push_back(Component);
  }

  // The root already carries its own trailing separator when it has one, so
  // only the joins between components need one. A drive-relative `C:foo` is
  // therefore left drive-relative rather than being promoted to `C:/foo`, which
  // names a different file.
  for (char C : Root) {
    Out.push_back(IsSeparator(C) ? '/' : C);
  }
  for (size_t Index = 0; Index != Components.size(); ++Index) {
    if (Index != 0) {
      Out.push_back('/');
    }
    Out.append(Components[Index].begin(), Components[Index].end());
  }

  if (bWindowsPaths) {
    for (char& C : Out) {
      C = llvm::toLower(C);
    }
  }
}

FModuleDefaults::FModuleDefaults() = default;
FModuleDefaults::~FModuleDefaults() = default;

void FModuleDefaults::SetWorkingDirectory(llvm::StringRef Directory) {
  WorkingDirectory = Directory;
}

FModuleDefaults::EAddDirectory FModuleDefaults::AddDirectory(
    llvm::StringRef Directory, FModuleDefault Default) {
  llvm::SmallString<256> Normalized;
  NormalizePath(Directory, WorkingDirectory, Normalized);
  if (Normalized.empty()) {
    return EAddDirectory::Empty;
  }
  // StringMap copies the key into its own allocator, so normalizing on the way
  // in costs nothing beyond the pass over the characters that copy makes anyway.
  auto [It, Inserted] = ByDirectory.try_emplace(Normalized, Default);
  if (!Inserted && It->second.Mode != Default.Mode) {
    return EAddDirectory::ConflictingMode;
  }
  return EAddDirectory::Added;
}

void FModuleDefaults::AddBuffer(std::unique_ptr<llvm::MemoryBuffer> Buffer) {
  Buffers.push_back(std::move(Buffer));
}

std::optional<FModuleDefault> FModuleDefaults::Lookup(
    SourceManager& SM, SourceLocation Loc, DiagnosticsEngine* Diags,
    bool bModeErrorsSkipped) {
  if (Loc.isInvalid()) {
    return std::nullopt;
  }

  const FileID FID = SM.getFileID(Loc);
  auto [It, Inserted] = ByFile.try_emplace(FID, FFileAnswer{});
  FFileAnswer& Answer = It->second;
  if (Inserted) {
    // A location with no file behind it is the predefines buffer, `<built-in>`
    // or a scratch buffer, none of which the build system can describe and none
    // of which holds source anybody wrote.
    if (SM.getFileEntryRefForID(FID)) {
      llvm::SmallString<256> Path;
      NormalizePath(SM.getFilename(Loc), WorkingDirectory, Path);

      // Longest directory prefix wins, so a module nested inside another
      // module's directory tree claims its own files. This mirrors
      // FindOwningModule in UnrealBuildTool, which walks the same way.
      llvm::StringRef Candidate(Path);
      while (!Candidate.empty()) {
        const size_t Slash = Candidate.rfind('/');
        if (Slash == llvm::StringRef::npos) {
          break;
        }
        Candidate = Candidate.substr(0, Slash);
        if (auto Found = ByDirectory.find(Candidate); Found != ByDirectory.end()) {
          Answer.Default = Found->second;
          break;
        }
      }
    } else {
      Answer.bDiagnosed = true;
    }
  }

  if (Answer.Default) {
    return Answer.Default;
  }

  // A system header is deliberately outside the table. The toolchain headers,
  // the platform SDK and every ThirdParty tree reach the compiler through
  // -isystem or /imsvc, and none of them belongs to a module.
  if (!Answer.bDiagnosed && Diags && !SM.isInSystemHeader(Loc)) {
    Answer.bDiagnosed = true;
    Diags->Report(Loc, diag::warn_autortfm_undeclared_default_mode)
        << SM.getFilename(Loc);
    Diags->Report(Loc, diag::note_autortfm_undeclared_default_mode_fixit);
    if (bModeErrorsSkipped) {
      Diags->Report(Loc, diag::note_autortfm_undeclared_default_mode_suppresses);
    }
  }
  return std::nullopt;
}

bool FModuleDefaults::IsUndeclared(SourceManager& SM, SourceLocation Loc) {
  if (Loc.isInvalid() || !SM.getFileEntryRefForID(SM.getFileID(Loc))) {
    return false;
  }
  return !Lookup(SM, Loc, /*Diags=*/nullptr) && !SM.isInSystemHeader(Loc);
}

llvm::Expected<std::shared_ptr<FModuleDefaults>> ParseModuleDefaults(
    FileManager& FileMgr, const std::vector<std::string>& Paths) {
  llvm::TimeTraceScope TimeScope("AutoRTFMParseModuleDefaults");

  auto Defaults = std::make_shared<FModuleDefaults>();
  llvm::vfs::FileSystem& VFS = FileMgr.getVirtualFileSystem();

  llvm::SmallString<256> WorkingDirectory(FileMgr.getFileSystemOpts().WorkingDir);
  if (WorkingDirectory.empty()) {
    if (llvm::ErrorOr<std::string> Current = VFS.getCurrentWorkingDirectory()) {
      WorkingDirectory = *Current;
    }
  }
  Defaults->SetWorkingDirectory(WorkingDirectory);

  for (const std::string& Path : Paths) {
    llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> Buffer =
        VFS.getBufferForFile(Path);
    if (!Buffer) {
      return llvm::createStringError(Buffer.getError(), "%s", Path.c_str());
    }

    const llvm::StringRef Contents = (*Buffer)->getBuffer();
    unsigned LineNumber = 0;
    for (llvm::StringRef Line : llvm::split(Contents, '\n')) {
      ++LineNumber;
      Line = Line.trim();
      if (Line.empty() || Line.front() == '#') {
        continue;
      }

      auto Fail = [&](llvm::StringRef Message) {
        return llvm::createStringError(llvm::inconvertibleErrorCode(),
                                       "%s:%u: %s", Path.c_str(), LineNumber,
                                       Message.str().c_str());
      };

      // <mode> <module> <directory>. The directory comes last, so a line splits
      // on the first two spaces without needing a tokenizer.
      llvm::StringRef ModeText;
      llvm::StringRef ModuleName;
      std::tie(ModeText, Line) = Line.split(' ');
      Line = Line.ltrim();
      std::tie(ModuleName, Line) = Line.split(' ');
      Line = Line.trim();

      const std::optional<autortfm_mode> Mode = ParseMode(ModeText);
      if (!Mode) {
        return Fail("expected an AutoRTFM mode (enable, disable, infer, open or "
                    "internal)");
      }
      if (ModuleName.empty()) {
        return Fail("expected a module name after the mode");
      }
      if (Line.starts_with('"')) {
        if (Line.size() < 2 || !Line.ends_with('"')) {
          return Fail("directory opens with a quote but does not close with one");
        }
        Line = Line.drop_front().drop_back();
      }
      const llvm::StringRef Directory = Line;
      if (Directory.empty()) {
        return Fail("expected a directory after the module name");
      }

      // ModuleName points into the buffer, which the table takes ownership of
      // below, so the name outlives the parse.
      switch (Defaults->AddDirectory(Directory, {*Mode, ModuleName})) {
        case FModuleDefaults::EAddDirectory::Added:
          break;
        case FModuleDefaults::EAddDirectory::Empty:
          return Fail("directory does not name a path");
        case FModuleDefaults::EAddDirectory::ConflictingMode:
          return Fail("directory is already declared with a different mode");
      }
    }

    Defaults->AddBuffer(std::move(*Buffer));
  }

  Defaults->SetActive();
  return Defaults;
}

FModuleDefaults& GetModuleDefaults(ASTContext& Context) {
  if (Context.AutoRTFMModuleDefaults) {
    return *Context.AutoRTFMModuleDefaults;
  }

  const std::vector<std::string>& Paths = Context.getLangOpts().AutoRTFMModuleDefaultsFiles;
  if (!Paths.empty()) {
    auto Parsed = ParseModuleDefaults(
        Context.getSourceManager().getFileManager(), Paths);
    if (Parsed) {
      Context.AutoRTFMModuleDefaults = std::move(*Parsed);
      return *Context.AutoRTFMModuleDefaults;
    }
    Context.getDiagnostics().Report(
        diag::err_autortfm_error_reading_module_defaults_files)
        << llvm::toString(Parsed.takeError());
  }

  // An empty table is cached whether the files were absent or unreadable, so a
  // broken file is reported once instead of once per query, and so the paths are
  // not re-read for every declaration.
  Context.AutoRTFMModuleDefaults = std::make_shared<FModuleDefaults>();
  return *Context.AutoRTFMModuleDefaults;
}

namespace {

// The active module defaults table and the location whose file decides D's
// default, or nullptr when no table applies to D. That is the case for a
// compilation without -fautortfm or without usable defaults files, and for a
// compiler builtin, which belongs to no module. The location is the first
// declaration's, so a header's answer and its .cpp's agree.
FModuleDefaults* GetDefaultsForDecl(const Decl* D, SourceLocation& OutLoc) {
  if (!D) {
    return nullptr;
  }
  ASTContext& Context = D->getASTContext();
  if (!Context.getLangOpts().AutoRTFM) {
    return nullptr;
  }
  FModuleDefaults& Defaults = GetModuleDefaults(Context);
  if (!Defaults.IsActive()) {
    return nullptr;
  }

  const Decl* Canonical = D->getCanonicalDecl();
  if (const auto* FD = dyn_cast<FunctionDecl>(Canonical);
      FD && FD->isImplicit() && FD->hasAttr<BuiltinAttr>()) {
    return nullptr;
  }

  OutLoc = Context.getSourceManager().getFileLoc(Canonical->getLocation());
  return &Defaults;
}

}  // namespace

std::optional<FModuleDefault> GetModuleDefault(const Decl* D,
                                               bool bDiagnoseUndeclared) {
  SourceLocation Loc;
  FModuleDefaults* Defaults = GetDefaultsForDecl(D, Loc);
  if (!Defaults) {
    return std::nullopt;
  }
  ASTContext& Context = D->getASTContext();
  return Defaults->Lookup(Context.getSourceManager(), Loc,
                          bDiagnoseUndeclared ? &Context.getDiagnostics()
                                              : nullptr,
                          Context.getLangOpts().AutoRTFMSkipUndeclaredDefaultModeErrors);
}

autortfm_mode GetModuleDefaultMode(const Decl* D, bool bDiagnoseUndeclared) {
  const std::optional<FModuleDefault> Default = GetModuleDefault(D, bDiagnoseUndeclared);
  return Default ? Default->Mode : autortfm_mode_enable;
}

bool IsModuleDefaultUndeclared(const Decl* D) {
  SourceLocation Loc;
  FModuleDefaults* Defaults = GetDefaultsForDecl(D, Loc);
  return Defaults &&
         Defaults->IsUndeclared(D->getASTContext().getSourceManager(), Loc);
}

}  // namespace clang::AutoRTFM
