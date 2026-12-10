// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EditorSubsystem.h"
#include "Logging/LogMacros.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "UObject/ObjectMacros.h"
#include "VerseWorkspaceFolder.h"

#include "VerseSourceEditorSubsystem.generated.h"

struct FFileStatData;

namespace Verse
{
	struct FDiagnostic;
}

namespace UE::Toolset
{
	class FToolsetRegistration;
}

/**
 * A span of Verse source text as a half-open range [start, end). All line and character positions
 * are 0-indexed; the end position (EndLine, EndCharacter) is exclusive. A single-line span has
 * StartLine == EndLine. A line value of -1 denotes the end of the file (its character is ignored),
 * so {-1, 0, -1, 0} is the end-of-file (append) position.
 */
USTRUCT(BlueprintType)
struct FVerseSourceSpan
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite, Category = "Verse Source Editor")
	int32 StartLine = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Verse Source Editor")
	int32 StartCharacter = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Verse Source Editor")
	int32 EndLine = 0;

	UPROPERTY(BlueprintReadWrite, Category = "Verse Source Editor")
	int32 EndCharacter = 0;
};

/** Severity of a Verse compiler diagnostic. */
UENUM(BlueprintType)
enum class EVerseBuildDiagnosticSeverity : uint8
{
	Error,
	Warning,
	Information,
	Hint,
};

/** A single Verse compiler diagnostic. */
USTRUCT(BlueprintType)
struct FVerseBuildDiagnostic
{
	GENERATED_BODY()

	FVerseBuildDiagnostic() = default;
	explicit FVerseBuildDiagnostic(const ::Verse::FDiagnostic& Diagnostic);

	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	EVerseBuildDiagnosticSeverity Severity = EVerseBuildDiagnosticSeverity::Error;

	/** Diagnostic reference code; 0 when none. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	int32 Code = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString Message;

	/** Path to the file the diagnostic refers to, as a virtual Verse path (a compiler path outside the project is reported as-is). */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString FilePath;

	/** Source span of the diagnostic within FilePath. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FVerseSourceSpan Span;
};

/** Carries the diagnostics produced by a Verse build. */
UCLASS(BlueprintType)
class UVerseBuildResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	bool SetValue(TArray<FVerseBuildDiagnostic>&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Diagnostics produced by the build; no Error-severity entry means the build succeeded. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	TArray<FVerseBuildDiagnostic> Value;
};

/** A single line matching a content search. */
USTRUCT(BlueprintType)
struct FVerseSearchMatch
{
	GENERATED_BODY()

	/** Virtual Verse path of the file the match was found in. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString FilePath;

	/**
	 * Span of the matched substring. Matches are single-line, so StartLine == EndLine and the span
	 * is [StartCharacter, EndCharacter) on that line.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FVerseSourceSpan Span;

	/** Full text of the matching line. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString LineText;
};

/** Kind of a filesystem entry. */
UENUM(BlueprintType)
enum class EVerseFileEntryType : uint8
{
	File,
	Directory,
};

/** A single entry in a directory listing. */
USTRUCT(BlueprintType)
struct FVerseFileEntry
{
	GENERATED_BODY()

	/** The entry's virtual Verse path. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString Name;

	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	EVerseFileEntryType Type = EVerseFileEntryType::File;
};

/** The Verse project the editor currently compiles. */
USTRUCT(BlueprintType)
struct FVerseSourceEditorProjectInfo
{
	GENERATED_BODY()

	/** Name of the active Verse project; empty when none is active. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString Name;

	/** Virtual path of the project's own Verse package (e.g. "/MyProject"), the root the editable paths live under. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString RootPath;

	/** Absolute directory holding the project's .verse sources, for callers that work with plain file APIs. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString ContentDirectory;

	/** False when no project is active, in which case every other field is empty and the file tools raise. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	bool bIsActive = false;
};

/** One mount of the Verse workspace: the project's own package, or a package it depends on. */
USTRUCT(BlueprintType)
struct FVerseWorkspaceFolderInfo
{
	GENERATED_BODY()

	/** Virtual path the file tools address this mount by, as ListFiles reports it. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString Path;

	/** Verse module path of the package (e.g. "/Fortnite.com/Devices"); empty for a grouping folder. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	FString VersePath;

	/** True when the mount cannot be edited: only the project's own package accepts the editing tools. */
	UPROPERTY(BlueprintReadOnly, Category = "Verse Source Editor")
	bool bIsReadOnly = false;
};

/**
 * Reads, searches, edits, and compiles the Verse source of the open Verse Project. File tools act on .verse files
 * addressed by their virtual Verse path (e.g. `/<project>/Sub/Foo.verse`). That root is project-specific (it is not
 * `/Game`), so pass `""` to address the root itself, and build paths from the ones GetProjectInfo, ListFiles and
 * SearchFiles return. The packages the project depends on are mounted read-only under the paths GetWorkspaceFolders lists.
 */
UCLASS()
class UVerseSourceEditorSubsystem : public UEditorSubsystem, public IToolsetProvider
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	virtual bool UsesInstanceDispatch() const override
	{
		return true;
	}

	virtual UObject* ResolveToolDispatchTarget() const override;

	/** Describe the active Verse project. Does not raise when none is active; check bIsActive. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	FVerseSourceEditorProjectInfo GetProjectInfo() const;

	/**
	 * List the mounts of the Verse workspace: the project's own package first, then the read-only folders it depends on
	 * (in UEFN the built-in digests share one, "/Built-in Digests"). Only the own package is listed until a build has run.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	TArray<FVerseWorkspaceFolderInfo> GetWorkspaceFolders() const;

	/**
	 * Compile the Verse code of the project. The build starts on a later tick and never waits on a dialog. From Python,
	 * await the result; a busy wait on it blocks the tick the build runs on.
	 * @return The build diagnostics once the build completes, plus a Warning per package left unsaved and per instance
	 * of a Verse class the build found missing; no Error-severity entry means the build succeeded.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable), Category = "Verse Source Editor")
	UVerseBuildResult* BuildAll();

	/** The diagnostics of the most recent Verse build, however it was started; empty before the first build. */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	TArray<FVerseBuildDiagnostic> GetLastBuildDiagnostics() const;

	/**
	 * Search .verse files for a pattern.
	 * @param Pattern         Text to find, within a single line; a line break is rejected.
	 * @param bRegex          Match Pattern as a regular expression, not a literal substring.
	 * @param bCaseSensitive  Match letter case exactly.
	 * @param PathGlob        Glob restricting which files are searched ("" = every .verse file ListFiles
	 *                        can reach). '*' and '?' match within a single path segment; a '**' segment
	 *                        matches across directories. A bare "*" will not match anything as there are no
	 *                        top-level files; lead with a '**' segment to match .verse files at any depth.
	 * @param MaxResults      Maximum matches to return; unset means unlimited.
	 * @return One match per matching line, in file then line order.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	TArray<FVerseSearchMatch> SearchFiles(
		const FString& Pattern,
		bool bRegex,
		bool bCaseSensitive,
		const FString& PathGlob,
		TOptional<int32> MaxResults) const;

	/**
	 * List a directory's .verse files and subdirectories (other files are omitted).
	 * @param Path        Directory path to list. An empty path ("") lists the project's own top-level Verse
	 *                    package plus the read-only packages it depends on, each as a directory entry.
	 * @param bRecursive  Descend into subdirectories.
	 * @return The directory's .verse files and subdirectories.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	TArray<FVerseFileEntry> ListFiles(const FString& Path, bool bRecursive) const;

	/**
	 * Render a directory's .verse files as a compact tree. Other files, and subdirectories with no .verse file
	 * anywhere beneath them, are omitted. Path's entries are unindented and their contents indented beneath them;
	 * files come before subdirectories, and a directory holding a single entry shares its line, joined by '/'.
	 * @param Path      Directory path to render. An empty path ("") renders every top-level package, as ListFiles
	 *                  does; each package is labeled by its full path (and listed even when it holds no .verse
	 *                  file), every other entry by its name alone.
	 * @param MaxDepth  Maximum number of levels below Path to render (1 = immediate children only); unset means
	 *                  unlimited.
	 * @return The tree, with directories suffixed by '/', then the directory and file counts.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	FString FileTree(const FString& Path, TOptional<int32> MaxDepth) const;

	/**
	 * Read a .verse file.
	 * @param Path  Path to a .verse file.
	 * @param Span  Region to read. Unset reads the whole file. Out-of-range positions are clamped.
	 * @return The file's text, or the text within Span when one is given.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Read"), Category = "Verse Source Editor")
	FString ReadFile(const FString& Path, TOptional<FVerseSourceSpan> Span) const;

	/**
	 * Create, overwrite, or edit a region of a .verse file.
	 * @param Path              Path to a .verse file.
	 * @param Content           Text to write; empty deletes the target region (or empties the file). No
	 *                          separator is inserted around the written region, so include a leading "\n"
	 *                          when starting a new line.
	 * @param Span              What to write. Unset overwrites the whole file. A span replaces that
	 *                          region of an existing file; a zero-width span inserts without replacing
	 *                          (an end-of-file span therefore appends).
	 * @param bCreateIfMissing  Create the file (and parent directories) when it does not exist. Applies
	 *                          to a whole-file write or an end-of-file append, not to a region replace.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	void WriteFile(
		const FString& Path,
		const FString& Content,
		TOptional<FVerseSourceSpan> Span,
		bool bCreateIfMissing);

	/**
	 * Replace OldString with NewString in a .verse file.
	 * @param Path         Path to a .verse file.
	 * @param OldString    Existing text to find.
	 * @param NewString    Replacement text. Must differ from OldString.
	 * @param bReplaceAll  Replace every occurrence. When false, OldString must occur exactly once.
	 * @return Number of occurrences replaced.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	int32 Replace(
		const FString& Path,
		const FString& OldString,
		const FString& NewString,
		bool bReplaceAll = false);

	/**
	 * Delete a .verse file, or a directory whose subtree contains only .verse files.
	 * @param Path        Path to delete. A file path must be a .verse file; a directory's subtree must
	 *                    contain no non-.verse file. The project root is rejected.
	 * @param bRecursive  Delete a non-empty directory recursively.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	void Delete(const FString& Path, bool bRecursive);

	/**
	 * Move/rename a .verse file, or a directory whose subtree contains only .verse files.
	 * @param SourcePath  Source path. A file source (and its destination) must be a .verse file; a directory
	 *                    source's subtree must contain no non-.verse file.
	 * @param DestinationPath    Destination; must not already exist; parent must exist; may not be inside a
	 *                    directory source.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	void Move(const FString& SourcePath, const FString& DestinationPath);

	/**
	 * Copy a .verse file, or a directory whose subtree contains only .verse files.
	 * @param SourcePath  Source path. A file source (and its destination) must be a .verse file; a directory
	 *                    source's subtree must contain no non-.verse file.
	 * @param DestinationPath    Destination; must not already exist; parent must exist; may not be inside a
	 *                    directory source.
	 * @param bRecursive  Required (true) when the source is a directory.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	void Copy(const FString& SourcePath, const FString& DestinationPath, bool bRecursive);

	/**
	 * Create a directory, including any missing parent directories.
	 * @param Path  Directory path to create.
	 */
	UFUNCTION(meta = (AICallable, PythonCallable, AIAccessMode = "Write"), Category = "Verse Source Editor")
	void CreateDirectory(const FString& Path);

private:
	using FNodeVisitor = TFunctionRef<bool(const FString& AbsolutePath, const FString& VirtualPath, const FFileStatData& Stat)>;

	FString GetActiveWorkspaceRoot() const;
	TArray<FVerseWorkspaceFolder> GetWorkspaceFolderSource() const;
	TMap<FString, FString> GetReadOnlyMounts() const;
	bool RequireActiveProject() const;
	bool ResolveContentPath(const FString& VirtualPath, FString& OutAbsolutePath, bool bRaiseErrors, FString* OutRefusalMessage = nullptr) const;
	bool ResolveVersePath(const FString& VirtualPath, FString& OutAbsolutePath) const;
	bool ResolveReadPath(const FString& VirtualPath, FString& OutAbsolutePath, FString& OutVirtualRootPrefix) const;
	bool WalkMatchingNodes(const FString& RootPath, const FString& Glob, int32 MaxDepth, bool bShowHidden, FNodeVisitor Visitor) const;

	TUniquePtr<UE::Toolset::FToolsetRegistration> ToolsetRegistration;

#if WITH_DEV_AUTOMATION_TESTS
	// Test-only overrides so the file tool specs need no real project: the resolved content root, and the
	// workspace folders the read-only mounts come from.
	TOptional<FString> WorkspaceRootOverride;
	TOptional<TArray<FVerseWorkspaceFolder>> WorkspaceFoldersOverride;
	void SetWorkspaceRootOverrideForTesting(const FString& Root);
	void SetWorkspaceFoldersOverrideForTesting(TOptional<TArray<FVerseWorkspaceFolder>> Folders);

	friend class FVerseSourceEditorSubsystemFileToolsSpec;
	friend class FVerseSourceEditorSubsystemPathResolutionSpec;
#endif
};

