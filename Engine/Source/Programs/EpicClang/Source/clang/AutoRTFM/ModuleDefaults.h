// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/Constants.h"

#include "clang/Basic/SourceLocation.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/ADT/StringRef.h"
#include "llvm/Support/Error.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace llvm {
class MemoryBuffer;
}  // namespace llvm

namespace clang {
class ASTContext;
class Decl;
class DiagnosticsEngine;
class FileManager;
class SourceManager;
}  // namespace clang

namespace clang::AutoRTFM {

// The AutoRTFM mode a build-system module publishes as the default for
// declarations written in the directories it owns, together with the module's
// name.
struct FModuleDefault {
  autortfm_mode Mode = autortfm_mode_enable;

  // Points into the FModuleDefaults that produced this value and lives exactly
  // as long as it does.
  llvm::StringRef Module;
};

// The directory-to-default-mode table parsed from the -autortfm-module-defaults
// files, plus the per-file answers derived from it.
//
// One instance is owned by the ASTContext.
//
// Every path is stored in the normalized form NormalizePath produces, and a
// queried filename is normalized the same way before it is matched, which is
// what lets the match be a plain longest-directory-prefix lookup.
class FModuleDefaults {
 public:
  FModuleDefaults();
  ~FModuleDefaults();

  FModuleDefaults(const FModuleDefaults&) = delete;
  FModuleDefaults& operator=(const FModuleDefaults&) = delete;

  // Returns true when the build system described this translation unit, which
  // means -autortfm-module-defaults was given and every file it named parsed.
  // An inactive table answers nothing and reports nothing, so a compilation
  // without the flag is unaffected, and one whose files are broken reports the
  // parse error on its own. A table that is active but declares no directory
  // still reports every file it is asked about, since an empty description is a
  // description that covers nothing.
  [[nodiscard]] bool IsActive() const { return bActive; }

  // Marks the table as the description of this translation unit. Call it once
  // the last file has parsed, since a table built from a file that failed
  // halfway describes nothing.
  void SetActive() { bActive = true; }

  // The default published for the file `Loc` sits in, or nullopt when no
  // declared directory contains that file, which is the caller's cue to fall
  // back on autortfm_mode_enable.
  //
  // When `Diags` is non-null and the file is neither covered nor a system
  // header, the undeclared-mode diagnostic is emitted. The answer is remembered
  // per FileID, so a file is reported once for each time the translation unit
  // enters it, which include guards make once in practice.
  //
  // `bModeErrorsSkipped` adds a note to that diagnostic saying that the mode
  // errors resting on the file's stand-in default are not reported, which is
  // true when LangOptions::AutoRTFMSkipUndeclaredDefaultModeErrors is set.
  [[nodiscard]] std::optional<FModuleDefault> Lookup(SourceManager& SM,
                                                     SourceLocation Loc,
                                                     DiagnosticsEngine* Diags,
                                                     bool bModeErrorsSkipped = false);

  // True when `Loc` sits in a file that no declared directory contains and that
  // is not a system header, which is exactly the file Lookup reports with the
  // undeclared-mode diagnostic. The default resolved for a declaration there is
  // the overall default standing in for an answer the build system did not
  // give, so a mode resting on it is a guess.
  [[nodiscard]] bool IsUndeclared(SourceManager& SM, SourceLocation Loc);

  // Sets the directory that a relative path is resolved against, which is the
  // compiler's working directory. Call it before adding any directory, since
  // every path is resolved as it goes in.
  void SetWorkingDirectory(llvm::StringRef Directory);

  // What AddDirectory made of a directory.
  enum class EAddDirectory {
    // The directory is in the table, either because this call put it there or
    // because it was already present with the same mode. A repeat naming a
    // different module is accepted, and the first name is the one kept. Two
    // modules that put the same unowned directory on their include paths, an
    // SDK's for instance, are both describing it correctly, so only a
    // disagreement about the mode is a conflict. The name decides nothing
    // beyond the wording of the note that says where a mode came from.
    Added,
    // The directory normalized away to nothing, so there is no path to key on.
    Empty,
    // The directory is already in the table with a different mode. The two
    // answers cannot both be right, and silently keeping one would make a
    // declaration's mode depend on line order.
    ConflictingMode,
  };

  // Adds one directory to the table.
  [[nodiscard]] EAddDirectory AddDirectory(llvm::StringRef Directory,
                                           FModuleDefault Default);

  // Takes ownership of a buffer the StringRefs in the table point into.
  void AddBuffer(std::unique_ptr<llvm::MemoryBuffer> Buffer);

 private:
  // What Lookup settled for one file, so the directory walk and the
  // diagnostic each happen once per file rather than once per declaration.
  struct FFileAnswer {
    std::optional<FModuleDefault> Default;
    bool bDiagnosed = false;
  };

  bool bActive = false;
  std::vector<std::unique_ptr<llvm::MemoryBuffer>> Buffers;
  llvm::SmallString<256> WorkingDirectory;
  llvm::StringMap<FModuleDefault> ByDirectory;
  llvm::DenseMap<FileID, FFileAnswer> ByFile;
};

// Rewrites `In` into `Out` in the form both the table and a queried filename are
// held in, so that matching one against the other is a byte comparison. `In` is
// resolved against `WorkingDirectory` when it is relative, separators become
// '/', '.' and '..' components are collapsed as far as the path's root allows, a
// trailing separator is dropped, and the whole path is lowercased where the host
// spells paths the way Windows does. Lowercasing follows the host path style
// rather than what any one filesystem does with case, since the style is what
// the compiler and the build system already agree on.
//
// `WorkingDirectory` may be empty, which leaves a relative path relative. A
// leading '..' is then kept, because such a path has nowhere to collapse it to.
void NormalizePath(llvm::StringRef In, llvm::StringRef WorkingDirectory,
                   llvm::SmallVectorImpl<char>& Out);

// Parses the -autortfm-module-defaults files into a table, or returns the first
// error encountered. `FileMgr` reads the files, so `Paths` follow the same
// relative-to-the-working-directory rule as every other path the compiler is
// given, and supplies the working directory the table resolves its own entries
// against.
[[nodiscard]] llvm::Expected<std::shared_ptr<FModuleDefaults>>
ParseModuleDefaults(FileManager& FileMgr,
                    const std::vector<std::string>& Paths);

// The table for `Context`, parsing the -autortfm-module-defaults files on the
// first call and reporting a parse failure as a diagnostic. An empty table is
// cached on failure, so a broken file is reported once rather than once per
// query. Never returns null.
FModuleDefaults& GetModuleDefaults(ASTContext& Context);

// The module default that applies to `D`, or nullopt when none does.
//
// The answer is taken from the file `D`'s *canonical* declaration was written
// in. Anchoring on the canonical declaration is what keeps the answer stable
// across the several declarations a function can have: a declaration in a
// header and a definition in a .cpp resolve alike, and so do CodeGen's
// declaration and definition hooks, which are handed different Decls for the
// same function.
//
// Returns nullopt for a compilation without -fautortfm, for one whose defaults
// files were absent or unreadable, and for a declaration with no file of its
// own, such as anything the compiler synthesized into the predefines buffer.
//
// A compiler builtin also returns nullopt.
//
// If `bDiagnoseUndeclared` is true, then a diagnostic is raised if no mode
// default is found for D.
[[nodiscard]] std::optional<FModuleDefault> GetModuleDefault(
    const Decl* D, bool bDiagnoseUndeclared = true);

// The mode GetDeclaredMode falls back on for a declaration that no attribute,
// and no template heuristic, decides. That is autortfm_mode_enable unless the
// build system published something else for the module the declaration was
// written in.
//
// Pass false for `bDiagnoseUndeclared` when the query is decorating a
// diagnostic rather than deciding a mode, since reporting a broken build from
// inside the note that explains another error puts it in the wrong place.
[[nodiscard]] autortfm_mode GetModuleDefaultMode(const Decl* D,
                                                 bool bDiagnoseUndeclared = true);

// True when the module default for D is undeclared in the sense of
// FModuleDefaults::IsUndeclared, so GetModuleDefaultMode answers with the overall
// default in place of a mode the build system did not publish. False for a
// compilation without module defaults, for a system header and for a
// declaration with no file of its own. Emits no diagnostic.
[[nodiscard]] bool IsModuleDefaultUndeclared(const Decl* D);

}  // namespace clang::AutoRTFM
