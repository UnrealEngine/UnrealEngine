// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VerseSourceEditorSubsystem.h"

#include "Algo/AnyOf.h"
#include "AsyncFunctionResult/AsyncFunctionResultUtils.h"
#include "Containers/StringConv.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Internationalization/Regex.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogVerbosity.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "String/ParseLines.h"
#include "Templates/Function.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "VerseVM/VVMVerseClass.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "ISolarisEditorModule.h"
#include "SolarisLoadCompilerModule.h"
#include "SolBuildResults.h"
#include "ToolsetCore/ToolsetRegistration.h"
#include "ULangUEUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseSourceEditorSubsystem)

DEFINE_LOG_CATEGORY_STATIC(LogVerseSourceEditorSubsystem, Log, All);

namespace UE::VerseSourceEditorSubsystem
{
	// Maps the compiler diagnostic's log verbosity onto the LSP-style severity the toolset reports.
	static EVerseBuildDiagnosticSeverity ConvertSeverity(ELogVerbosity::Type Severity)
	{
		switch (Severity & ELogVerbosity::VerbosityMask)
		{
		case ELogVerbosity::Fatal:
		case ELogVerbosity::Error:
			return EVerseBuildDiagnosticSeverity::Error;
		case ELogVerbosity::Warning:
			return EVerseBuildDiagnosticSeverity::Warning;
		case ELogVerbosity::Display:
		case ELogVerbosity::Log:
			return EVerseBuildDiagnosticSeverity::Information;
		default:
			return EVerseBuildDiagnosticSeverity::Hint;
		}
	}

	/**
	 * Convert an absolute .verse file or directory path to its virtual Verse path -- the mounted package
	 * path the file tools accept and the asset registry reports, e.g. "/Game/Sub/Foo.verse" (a directory
	 * has no extension: "/Game/Sub"). Returns false when AbsolutePath maps to no mounted content root.
	 */
	static bool MakeVerseVirtualPath(const FString& AbsolutePath, FString& OutVirtualPath)
	{
		// AllowDots: a "Foo.Bar.verse" snippet yields package "/Game/Sub/Foo.Bar"; its interior dot would
		// otherwise be rejected as an illegal package-name character. The conversion strips the extension,
		// so re-attach the on-disk one to reproduce the registry's hybrid "/Game/.../X.verse" form -- the
		// form that round-trips back through ResolveVersePath.
		FString PackageName;
		if (!FPackageName::TryConvertFilenameToLongPackageName(
				AbsolutePath, PackageName, /*OutFailureReason=*/ nullptr, FPackageName::EConvertFlags::AllowDots))
		{
			return false;
		}
		OutVirtualPath = PackageName + FPaths::GetExtension(AbsolutePath, /*bIncludeDot=*/ true);
		return true;
	}
}

FVerseBuildDiagnostic::FVerseBuildDiagnostic(const ::Verse::FDiagnostic& Diagnostic)
{
	Severity = UE::VerseSourceEditorSubsystem::ConvertSeverity(Diagnostic.Info.Severity);
	Code = Diagnostic.Info.ReferenceCode;
	Message = Diagnostic.Info.Message;
	// FDiagnosticLocus row/column spans are 1-indexed (MakeDiagnosticLocus adds 1 to the compiler's
	// natively 0-indexed uLang range); subtract it to report the 0-indexed, end-exclusive span. The columns
	// are still UTF-8 byte offsets here; ConvertDiagnostics turns them into characters.
	FilePath = Diagnostic.Location.FilePath;
	// Report the compiler's absolute on-disk path as a virtual Verse path, matching the file tools so the
	// LLM can round-trip it back into ReadFile/SearchFiles. Best-effort: a path under no mounted content root (a
	// built-in/digest outside the project) is left as the compiler emitted it.
	FString VirtualFilePath;
	if (UE::VerseSourceEditorSubsystem::MakeVerseVirtualPath(FilePath, VirtualFilePath))
	{
		FilePath = MoveTemp(VirtualFilePath);
	}
	Span.StartLine = Diagnostic.Location.RowSpan.X - 1;
	Span.StartCharacter = Diagnostic.Location.ColSpan.X - 1;
	Span.EndLine = Diagnostic.Location.RowSpan.Y - 1;
	Span.EndCharacter = Diagnostic.Location.ColSpan.Y - 1;
}

namespace UE::VerseSourceEditorSubsystem
{
	static int32 ByteColumnToCharacterColumn(const FString& LineText, int32 ByteColumn)
	{
		const FTCHARToUTF8 LineUtf8(*LineText);
		const int32 ByteColumnInsideLine = FMath::Min(ByteColumn, LineUtf8.Length());
		return FUTF8ToTCHAR(LineUtf8.Get(), ByteColumnInsideLine).Length() + (ByteColumn - ByteColumnInsideLine);
	}

	static const TArray<FString>& FindOrLoadLines(const FString& AbsoluteFilePath, TMap<FString, TArray<FString>>& LinesByFilePath)
	{
		if (const TArray<FString>* CachedLines = LinesByFilePath.Find(AbsoluteFilePath))
		{
			return *CachedLines;
		}

		TArray<FString>& Lines = LinesByFilePath.Add(AbsoluteFilePath);
		if (!FFileHelper::LoadFileToStringArray(Lines, *AbsoluteFilePath))
		{
			UE_LOGF(LogVerseSourceEditorSubsystem, Verbose, "Could not read '%ls'; its diagnostic columns stay in UTF-8 bytes.", *AbsoluteFilePath);
		}
		return Lines;
	}

	static int32 ConvertColumnForLine(const TArray<FString>& Lines, int32 Line, int32 ByteColumn)
	{
		if (!Lines.IsValidIndex(Line))
		{
			UE_LOGF(LogVerseSourceEditorSubsystem, Verbose, "Line %d is outside the file; its diagnostic column %d stays in UTF-8 bytes.", Line, ByteColumn);
			return ByteColumn;
		}
		return ByteColumnToCharacterColumn(Lines[Line], ByteColumn);
	}

	static TArray<FVerseBuildDiagnostic> ConvertDiagnostics(const FSolBuildResults& Results)
	{
		TArray<FVerseBuildDiagnostic> Diagnostics;
		Diagnostics.Reserve(Results.BuildDiagnostics.Num());
		TMap<FString, TArray<FString>> LinesByFilePath;
		for (const ::Verse::FDiagnostic& Diagnostic : Results.BuildDiagnostics)
		{
			FVerseBuildDiagnostic& Converted = Diagnostics.Emplace_GetRef(Diagnostic);
			const TArray<FString>& Lines = FindOrLoadLines(Diagnostic.Location.FilePath, LinesByFilePath);
			Converted.Span.StartCharacter = ConvertColumnForLine(Lines, Converted.Span.StartLine, Converted.Span.StartCharacter);
			Converted.Span.EndCharacter = ConvertColumnForLine(Lines, Converted.Span.EndLine, Converted.Span.EndCharacter);
		}
		return Diagnostics;
	}

	static FVerseBuildDiagnostic MakeWarning(FString&& FilePath, FString&& Message)
	{
		FVerseBuildDiagnostic Diagnostic;
		Diagnostic.Severity = EVerseBuildDiagnosticSeverity::Warning;
		Diagnostic.FilePath = MoveTemp(FilePath);
		Diagnostic.Message = MoveTemp(Message);
		return Diagnostic;
	}

	static void AppendUnsavedPackageDiagnostics(TArray<FVerseBuildDiagnostic>& Diagnostics)
	{
		TArray<UPackage*> DirtyPackages;
		FEditorFileUtils::GetDirtyPackages(DirtyPackages);
		for (const UPackage* DirtyPackage : DirtyPackages)
		{
			FString PackageName = DirtyPackage->GetName();
			FString Message = FString::Printf(TEXT("'%s' has unsaved changes; Verse code that references its assets may not build until it is saved."), *PackageName);
			Diagnostics.Add(MakeWarning(MoveTemp(PackageName), MoveTemp(Message)));
		}
	}

	static void AppendStaleInstanceDiagnostics(const TSet<UObject*>& Instances, TArray<FVerseBuildDiagnostic>& Diagnostics)
	{
		for (const UObject* Instance : Instances)
		{
			const UVerseClass* StaleClass = CastChecked<UVerseClass>(Instance->GetClass());
			FString InstancePath = Instance->GetPathName();
			FString Message = FString::Printf(TEXT("'%s' is an instance of the stale Verse class %s that no longer exists; it will not work until the class is redefined and the map is reloaded."), *InstancePath, *StaleClass->PreviousPathName);
			Diagnostics.Add(MakeWarning(MoveTemp(InstancePath), MoveTemp(Message)));
		}
	}
}

void UVerseSourceEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	ToolsetRegistration = MakeUnique<UE::Toolset::FToolsetRegistration>(GetClass());
}

void UVerseSourceEditorSubsystem::Deinitialize()
{
	ToolsetRegistration.Reset();
	Super::Deinitialize();
}

UObject* UVerseSourceEditorSubsystem::ResolveToolDispatchTarget() const
{
	// Asked of the class default object; the tools run on the instance the editor owns.
	return GEditor ? GEditor->GetEditorSubsystem<UVerseSourceEditorSubsystem>() : nullptr;
}

UVerseBuildResult* UVerseSourceEditorSubsystem::BuildAll()
{
	using namespace UE::AsyncFunctionResult;

	if (!ISolarisLoadCompilerModule::IsLoaded() || !ISolarisEditorModule::IsModuleLoaded())
	{
		return MakeErrorResult<UVerseBuildResult>(TEXT("the Verse compiler is not available in this editor session."));
	}

	if (GetActiveWorkspaceRoot().IsEmpty())
	{
		return MakeErrorResult<UVerseBuildResult>(TEXT("no project is active."));
	}

	if (!ISolarisLoadCompilerModule::Get().IsBuildingAllowed())
	{
		return MakeErrorResult<UVerseBuildResult>(TEXT("Verse building is currently disabled (a project may still be loading)."));
	}

	// A file sandbox overlay is not fully reflected by a live Verse build, so building Verse while one is active
	// would produce results that do not match the sandboxed edits. Supporting a Verse build under a sandbox
	// belongs in the sandbox modules, not here; until then, disallow it.
	if (IFileManager::Get().IsSandboxEnabled())
	{
		return MakeErrorResult<UVerseBuildResult>(TEXT("building Verse while a file sandbox is active is not supported."));
	}

	// Running the build on a later tick, not inline.
	// MCP tools and Python both invoke this through a Blueprint-VM ProcessEvent frame. The build reinstances
	// Verse/Blueprint classes (FBlueprintCompileReinstancer::ReplaceInstancesOfClass via
	// FSolarisRuntime::ProcessReinstancingQueue), which would replace the very class objects whose UFunction
	// is still executing on the stack and produce an access violation.
	// The editor's Build button does not hit this because it runs on a normal editor tick.
	// Deferring to the next tick lets the ProcessEvent frame unwind first, exactly like the UI, and the async result completes when the build finishes.
	return RunOnNextTick<UVerseBuildResult>(
		[](const TStrongObjectPtr<UVerseBuildResult>& StrongResult)
		{
			if (!ISolarisEditorModule::IsModuleLoaded())
			{
				StrongResult->SetError(TEXT("the Verse compiler is not available in this editor session."));
				return;
			}

			// Unsaved packages are listed before the build: the build itself dirties the objects it strips stale references from.
			TArray<FVerseBuildDiagnostic> UnsavedPackageDiagnostics;
			UE::VerseSourceEditorSubsystem::AppendUnsavedPackageDiagnostics(UnsavedPackageDiagnostics);

			// BuildScriptsWithResults is synchronous and the handle is removed right after it, so the reference capture outlives every broadcast.
			TArray<FVerseBuildDiagnostic> StaleInstanceDiagnostics;
			const FDelegateHandle StaleInstancesHandle = FCoreUObjectDelegates::OnVerseDeadObjectReferences.AddLambda(
				[&StaleInstanceDiagnostics](const TSet<UClass*>& /*DeadClasses*/, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances)
				{
					UE::VerseSourceEditorSubsystem::AppendStaleInstanceDiagnostics(ActiveInstances, StaleInstanceDiagnostics);
					UE::VerseSourceEditorSubsystem::AppendStaleInstanceDiagnostics(TemplateInstances, StaleInstanceDiagnostics);
				});
			const TSharedPtr<FSolBuildResults> Results = ISolarisEditorModule::Get().BuildScriptsWithResults(ISolarisEditorModule::EBuildScriptsInstigator::Unattended);
			FCoreUObjectDelegates::OnVerseDeadObjectReferences.Remove(StaleInstancesHandle);
			if (!Results.IsValid())
			{
				StrongResult->SetError(TEXT("Verse building is currently disabled (a project may still be loading)."));
				return;
			}

			TArray<FVerseBuildDiagnostic> Diagnostics = UE::VerseSourceEditorSubsystem::ConvertDiagnostics(*Results);
			Diagnostics.Append(MoveTemp(StaleInstanceDiagnostics));
			Diagnostics.Append(MoveTemp(UnsavedPackageDiagnostics));
			UE_LOGF(LogVerseSourceEditorSubsystem, Verbose, "BuildAll: %d diagnostic(s); build %ls.",
				Diagnostics.Num(), Results->HasBuildFailures() ? TEXT("failed") : TEXT("succeeded"));
			StrongResult->SetValue(MoveTemp(Diagnostics));
		});
}

TArray<FVerseBuildDiagnostic> UVerseSourceEditorSubsystem::GetLastBuildDiagnostics() const
{
	if (!ISolarisLoadCompilerModule::IsLoaded())
	{
		return {};
	}
	return UE::VerseSourceEditorSubsystem::ConvertDiagnostics(*ISolarisLoadCompilerModule::Get().GetLastResults());
}

// Path-agnostic file-tool helpers the UVerseSourceEditorSubsystem methods build on: pure path/text/glob utilities.
// Anything that depends on the open project's state (the workspace root, the workspace folders, the overrides)
// is a UVerseSourceEditorSubsystem member instead, defined further below.
namespace UE::VerseSourceEditorSubsystem
{
	/** Maximum per-file size SearchFiles will scan. Files above this are skipped with a Verbose log. */
	static constexpr int64 SearchMaxFileBytes = 64 * 1024 * 1024;

	/** Maximum on-disk file size ReadFile / Replace / WriteFile will open. */
	static constexpr int64 ReadFileMaxFileBytes = 16 * 1024 * 1024;

	/** Hidden-leaf convention: leading-dot. */
	static bool IsHiddenLeaf(const FStringView& Leaf)
	{
		return !Leaf.IsEmpty() && Leaf[0] == TEXT('.');
	}

	/** True when Path is a Verse source file (a ".verse" extension, case-insensitive). */
	static bool IsVerseFilePath(const FString& Path)
	{
		return FPaths::GetExtension(Path, /*bIncludeDot=*/ false).Equals(TEXT("verse"), ESearchCase::IgnoreCase);
	}

	/**
	 * True when a .verse file sits anywhere beneath AbsoluteDir, stopping at the first one found. Skips hidden and
	 * symlinked entries, as UVerseSourceEditorSubsystem::WalkMatchingNodes does. A directory that no longer exists holds none.
	 */
	static bool ContainsVerseFile(const FString& AbsoluteDir)
	{
		IFileManager& FileManager = IFileManager::Get();
		bool bFound = false;
		TArray<FString> Subdirectories;
		FileManager.IterateDirectoryStat(*AbsoluteDir, [&FileManager, &bFound, &Subdirectories](const TCHAR* Filename, const FFileStatData& Stat) -> bool
			{
				if (IsHiddenLeaf(FPaths::GetCleanFilename(Filename)) || FileManager.IsSymlink(Filename))
				{
					return true;
				}
				if (Stat.bIsDirectory)
				{
					Subdirectories.Add(Filename);
					return true;
				}
				bFound = IsVerseFilePath(Filename);
				return !bFound;
			});
		return bFound || Algo::AnyOf(Subdirectories, [](const FString& Subdirectory) { return ContainsVerseFile(Subdirectory); });
	}

	/**
	 * Raises a script error and returns true when Path is not a .verse file. Call before any I/O so
	 * non-Verse paths are rejected immediately.
	 */
	static bool RejectIfNotVerseFile(const FString& Path)
	{
		if (IsVerseFilePath(Path))
		{
			return false;
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not a Verse source file."), *Path));
		return true;
	}

	static bool RejectIfDestinationParentMissing(const FString& DestinationAbsolutePath, const FString& DestinationPath)
	{
		if (IFileManager::Get().DirectoryExists(*FPaths::GetPath(DestinationAbsolutePath)))
		{
			return false;
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("parent folder of destination '%s' does not exist; create it with CreateDirectory first."), *DestinationPath));
		return true;
	}

	/**
	 * Tell the asset registry a .verse file appeared/disappeared on disk at AbsolutePath, the same way the
	 * editor's directory watcher would. Without this, the Verse compiler never learns a package's file set
	 * changed (a write straight to disk bypasses the watcher), so a later build reports "No packages found
	 * requiring compilation" and ignores files the tools created/deleted/moved. Best-effort and quiet:
	 * VerseCreated/VerseDeleted no-op for paths outside a mounted content root (e.g. a .verse file the tools
	 * legitimately place outside the project's Content tree), and the asset registry is absent in non-editor
	 * contexts -- in neither case is that an error worth surfacing to the caller.
	 *
	 * bCreated=true announces a new/changed file (-> OnVerseAdded); false announces a removal (-> OnVerseRemoved).
	 */
	static void NotifyAssetRegistryOfVerseFile(const FString& AbsolutePath, bool bCreated)
	{
		IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (AssetRegistry == nullptr)
		{
			return;
		}
		if (bCreated)
		{
			AssetRegistry->VerseCreated(AbsolutePath);
		}
		else
		{
			AssetRegistry->VerseDeleted(AbsolutePath);
		}
	}

	/**
	 * Normalizes every line ending in Text to LF: CRLF first, then any standalone CR.
	 *
	 * Both passes matter, and the order does. UE::String::ParseLines -- and so SplitLines, and the line
	 * numbers SearchFiles and ReadFile report -- ends a line on a lone CR, while LocateOffset counts only LF.
	 * Leaving a CR behind makes those two disagree about where a line begins, so a span round-tripped from a
	 * reported line number resolves against the wrong text. Replacing CR before CRLF would turn each CRLF
	 * into two line breaks.
	 */
	static void NormalizeToLineFeeds(FString& Text)
	{
		Text.ReplaceInline(TEXT("\r\n"), TEXT("\n"), ESearchCase::CaseSensitive);
		Text.ReplaceInline(TEXT("\r"), TEXT("\n"), ESearchCase::CaseSensitive);
	}

	/**
	 * Splits text into lines with terminator semantics: a trailing newline does not yield an extra empty
	 * line, and interior empty lines are preserved. Thin adapter over UE::String::ParseLines collecting
	 * owned FStrings; empty input yields no lines.
	 */
	static void SplitLines(const FString& Text, TArray<FString>& OutLines)
	{
		OutLines.Reset();
		if (Text.IsEmpty())
		{
			return;
		}
		UE::String::ParseLines(FStringView(Text),
			[&OutLines](FStringView Line) { OutLines.Emplace(Line); });
	}

	/**
	 * Resolves a 0-indexed (Line, Character) position to a flat character offset in Text, which must
	 * use LF line endings. Lines are separated by '\n'; the logical line count matches SplitLines (a
	 * trailing newline does not add an empty final line). Line == LineCount is the end-of-file append
	 * position (offset == Text.Len()), and Character is measured within the line, excluding the
	 * terminating newline.
	 *
	 * bAllowClamp selects the out-of-range policy. When true (lenient reads), a Line past EOF resolves
	 * to the end of the text and a Character past the line resolves to the line end. When false (strict
	 * writes), either raises a descriptive message in OutError and returns false. A negative position
	 * is clamped to 0 when lenient and rejected when strict.
	 */
	static bool LocateOffset(
		const FString& Text,
		int32 Line,
		int32 Character,
		bool bAllowClamp,
		int32& OutOffset,
		FString& OutError)
	{
		OutOffset = 0;
		OutError.Reset();

		const int32 Length = Text.Len();

		// End-of-file sentinel: a line of -1 means "the end of the file"; the character is ignored.
		// Checked before the negative-rejection below so it is accepted under both policies.
		if (Line == -1)
		{
			OutOffset = Length;
			return true;
		}

		if (Line < 0 || Character < 0)
		{
			if (!bAllowClamp)
			{
				OutError = FString::Printf(
					TEXT("position (line %d, character %d) must not be negative"), Line, Character);
				return false;
			}
			Line = FMath::Max(0, Line);
			Character = FMath::Max(0, Character);
		}

		// Offset where each logical line begins. A '\n' starts a new line only when it is not the final
		// character (a trailing newline does not introduce an empty final line), matching SplitLines.
		TArray<int32> LineStarts;
		LineStarts.Add(0);
		for (int32 Index = 0; Index < Length; ++Index)
		{
			if (Text[Index] == TEXT('\n') && Index + 1 < Length)
			{
				LineStarts.Add(Index + 1);
			}
		}
		const int32 LineCount = (Length == 0) ? 0 : LineStarts.Num();

		if (Line > LineCount)
		{
			if (!bAllowClamp)
			{
				OutError = FString::Printf(
					TEXT("line %d is past the end of file (file has %d line(s))"), Line, LineCount);
				return false;
			}
			OutOffset = Length;
			return true;
		}

		// Line == LineCount is the end-of-file append position; it has no line content.
		if (Line == LineCount)
		{
			if (Character > 0)
			{
				if (!bAllowClamp)
				{
					OutError = FString::Printf(
						TEXT("character %d is past the end-of-file append position (line %d)"), Character, Line);
					return false;
				}
			}
			OutOffset = Length;
			return true;
		}

		const int32 LineStart = LineStarts[Line];
		int32 LineEnd = LineStart;
		while (LineEnd < Length && Text[LineEnd] != TEXT('\n'))
		{
			++LineEnd;
		}
		const int32 LineLength = LineEnd - LineStart;

		if (Character > LineLength)
		{
			if (!bAllowClamp)
			{
				OutError = FString::Printf(
					TEXT("character %d is past the end of line %d (line length %d)"),
					Character, Line, LineLength);
				return false;
			}
			Character = LineLength;
		}

		OutOffset = LineStart + Character;
		return true;
	}

	/**
	 * Validates that no component of AbsolutePath beneath AbsoluteRoot is a symbolic link. AbsoluteRoot
	 * itself is not checked. Both inputs must already be normalized and lexically contained. Returns true
	 * when no symlinked component was found; false on the first one (OutOffendingComponent receives it).
	 * Pure: no script error is raised.
	 */
	static bool ValidateNoSymlinkBeneathRoot(
		const FString& AbsoluteRoot,
		const FString& AbsolutePath,
		FString& OutOffendingComponent)
	{
		OutOffendingComponent.Reset();

		if (AbsolutePath.Equals(AbsoluteRoot))
		{
			return true;
		}

		const FString Descendant = AbsolutePath.RightChop(AbsoluteRoot.Len() + 1);

		TArray<FString> Parts;
		Descendant.ParseIntoArray(Parts, TEXT("/"), /*InCullEmpty=*/ true);

		IFileManager& FileManager = IFileManager::Get();
		FString CurrentAbsolutePath = AbsoluteRoot;

		for (const FString& Part : Parts)
		{
			CurrentAbsolutePath = CurrentAbsolutePath + TEXT('/') + Part;

			const bool bExists =
				FileManager.FileExists(*CurrentAbsolutePath)
				|| FileManager.DirectoryExists(*CurrentAbsolutePath);
			if (!bExists)
			{
				return true;
			}

			if (FileManager.IsSymlink(*CurrentAbsolutePath))
			{
				OutOffendingComponent = CurrentAbsolutePath;
				return false;
			}
		}

		return true;
	}

	/**
	 * Walks AbsoluteDir recursively, returning true on the first file whose extension is not ".verse".
	 * Directory mutation tools call this before acting on a directory: a directory may only be deleted,
	 * moved or copied when its whole subtree is Verse source. Subject to a TOCTOU window before the
	 * operation that follows; documented as a known limitation.
	 * A symlinked or junctioned entry, file or directory, counts as non-Verse too: the delete/copy that
	 * follows would cross it into its target (outside the project root), and a directory link can cycle
	 * the walk. On Windows the check covers every reparse point, so a cloud-placeholder file (OneDrive
	 * Files On-Demand) refuses the subtree as well.
	 */
	static bool SubtreeContainsNonVerseFile(const FString& AbsoluteDir)
	{
		IFileManager& FileManager = IFileManager::Get();
		bool bFound = false;
		FileManager.IterateDirectoryStatRecursively(*AbsoluteDir,
			[&FileManager, &bFound, &AbsoluteDir](const TCHAR* Filename, const FFileStatData& Stat) -> bool
			{
				if (FileManager.IsSymlink(Filename))
				{
					UE_LOGF(LogVerseSourceEditorSubsystem, Verbose, "Refusing the subtree of '%ls': '%ls' is a link or another reparse point.", *AbsoluteDir, Filename);
					bFound = true;
					return false;
				}
				if (Stat.bIsDirectory)
				{
					return true;
				}
				if (!IsVerseFilePath(FPaths::GetCleanFilename(Filename)))
				{
					bFound = true;
					return false;
				}
				return true;
			});
		return bFound;
	}

	/**
	 * True when AbsoluteDest lies inside the directory AbsoluteSource. Both mutation tools reject this up
	 * front: CopyDirectoryTree enumerates the source while writing into it, so a nested destination
	 * reappears in the walk and is copied into itself until the path limit, and a directory cannot be
	 * moved into itself. Both paths must already be normalized.
	 */
	static bool IsPathInsideDirectory(const FString& AbsoluteDest, const FString& AbsoluteSource)
	{
		return AbsoluteDest.StartsWith(AbsoluteSource + TEXT("/"), ESearchCase::IgnoreCase);
	}

	/**
	 * Appends to OutVerseFiles every .verse file at AbsolutePath: the file itself when it is a .verse file,
	 * or every .verse file in its subtree when it is a directory. Used to drive asset-registry notification
	 * for whole-directory mutations (a directory delete/move can change many packages' file sets at once).
	 * Call BEFORE the mutation so the paths still exist to be enumerated.
	 */
	static void CollectVerseFilesUnder(const FString& AbsolutePath, TArray<FString>& OutVerseFiles)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.DirectoryExists(*AbsolutePath))
		{
			FileManager.IterateDirectoryStatRecursively(*AbsolutePath,
				[&OutVerseFiles](const TCHAR* Filename, const FFileStatData& Stat) -> bool
				{
					if (!Stat.bIsDirectory && IsVerseFilePath(FPaths::GetCleanFilename(Filename)))
					{
						OutVerseFiles.Add(Filename);
					}
					return true;
				});
		}
		else if (IsVerseFilePath(AbsolutePath))
		{
			OutVerseFiles.Add(AbsolutePath);
		}
	}

	// A grouping folder the module adds (UEFN's "Built-in Digests") carries no leading '/', while every path the tools
	// report and accept does, so such a folder is addressed as "/<name>".
	static FString MakeMountPath(const FString& FolderName)
	{
		return FolderName.StartsWith(TEXT("/")) ? FolderName : TEXT("/") + FolderName;
	}

	// A workspace folder the read tools mount besides the project's own package: named, on disk, and neither the
	// content root nor under it (those files are already reachable through the Verse root ""). OutAbsoluteDir
	// receives the folder's normalized absolute directory either way.
	static bool IsReadOnlyMountFolder(const FVerseWorkspaceFolder& Folder, const FString& ContentRoot, FString& OutAbsoluteDir)
	{
		OutAbsoluteDir = FPaths::ConvertRelativePathToFull(Folder.DiskPath);
		FPaths::NormalizeDirectoryName(OutAbsoluteDir);
		return !Folder.Name.IsEmpty()
			&& !Folder.DiskPath.IsEmpty()
			&& !OutAbsoluteDir.Equals(ContentRoot, ESearchCase::IgnoreCase)
			&& !IsPathInsideDirectory(OutAbsoluteDir, ContentRoot);
	}

	// Globstar-style matcher: '**' matches any sequence of path segments (including zero); '*' / '?'
	// within a segment delegate to FString::MatchesWildcard and therefore don't cross '/'.
	//
	// FailedStates memoizes the (Glob index, Path index) pairs already proven not to match. Without it each
	// '**' re-explores every suffix a later one has already rejected, so "**/**/**/**/x" costs O(Path^Globs)
	// -- and the glob comes straight from the caller, so such a pattern would stall the editor. Memoized,
	// every state is visited once.
	static bool MatchGlobSegments(
		const TArray<FString>& Glob, int32 GlobIndex,
		const TArray<FString>& Path, int32 PathIndex,
		TBitArray<>& FailedStates)
	{
		const int32 StateIndex = GlobIndex * (Path.Num() + 1) + PathIndex;
		if (FailedStates[StateIndex])
		{
			return false;
		}

		// Single exit below, so every failing state is recorded exactly once.
		bool bMatches = false;
		if (GlobIndex == Glob.Num())
		{
			bMatches = (PathIndex == Path.Num());
		}
		else if (Glob[GlobIndex] == TEXT("**"))
		{
			for (int32 Skip = 0; !bMatches && PathIndex + Skip <= Path.Num(); ++Skip)
			{
				bMatches = MatchGlobSegments(Glob, GlobIndex + 1, Path, PathIndex + Skip, FailedStates);
			}
		}
		else if (PathIndex < Path.Num() && Path[PathIndex].MatchesWildcard(Glob[GlobIndex], ESearchCase::CaseSensitive))
		{
			bMatches = MatchGlobSegments(Glob, GlobIndex + 1, Path, PathIndex + 1, FailedStates);
		}

		if (!bMatches)
		{
			FailedStates[StateIndex] = true;
		}
		return bMatches;
	}

	/** Matches a node's path segments against a parsed glob, sizing the matcher's memo for this pair. */
	static bool MatchGlobSegments(const TArray<FString>& Glob, const TArray<FString>& Path)
	{
		TBitArray<> FailedStates(false, (Glob.Num() + 1) * (Path.Num() + 1));
		return MatchGlobSegments(Glob, 0, Path, 0, FailedStates);
	}

	/** First-match span within a single line: 0-based half-open [Start, End). Start==INDEX_NONE = no match. */
	struct FLineMatch
	{
		int32 Start = INDEX_NONE;
		int32 End = INDEX_NONE;
	};

	/**
	 * Returns the span of the first regex match within Input, or {INDEX_NONE} if no match. Pattern must
	 * already be compiled -- compilation is the expensive part of ICU regex.
	 */
	static FLineMatch FindFirstMatch(FStringView Input, const FRegexPattern& Pattern)
	{
		FRegexMatcher Matcher(Pattern, FString(Input));
		if (!Matcher.FindNext())
		{
			return {};
		}
		return { Matcher.GetMatchBeginning(), Matcher.GetMatchEnding() };
	}

	/** Returns the span of the first occurrence of LiteralPattern within Input, or {INDEX_NONE} if none. */
	static FLineMatch FindFirstMatch(
		FStringView Input,
		FStringView LiteralPattern,
		ESearchCase::Type SearchCase)
	{
		const int32 Start = Input.Find(LiteralPattern, 0, SearchCase);
		if (Start == INDEX_NONE)
		{
			return {};
		}
		return { Start, Start + LiteralPattern.Len() };
	}
}

// The resolved root the file tools confine paths to: the project's "Content" folder, mounted as the
// project's Verse package root. A .verse file is recognized only when it lives under Content -- anything
// outside fails the lexical containment check. The test override stands in for this resolved Content root
// directly (returned verbatim, not re-suffixed with Content).
//
// The host pushes this root into Solaris rather than the toolset pulling it from the host: it supplies the
// root plugin's content dir as entry 0. Entries past 0 are the project's non-root plugins, which are
// deliberately outside the sandbox. Empty until the host publishes a project, and cleared again on close,
// which is what makes the "no project" check below work without knowing anything about the host.
FString UVerseSourceEditorSubsystem::GetActiveWorkspaceRoot() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (WorkspaceRootOverride.IsSet())
	{
		return WorkspaceRootOverride.GetValue();
	}
#endif
	if (!ISolarisEditorModule::IsModuleLoaded())
	{
		return FString();
	}

	const TConstArrayView<uLang::CUTF8String> ContentDirs = ISolarisEditorModule::Get().GetProjectContentDirs();
	return ContentDirs.IsEmpty() ? FString() : FULangConversionUtils::ULangStrToFString(ContentDirs[0]);
}

FVerseSourceEditorProjectInfo UVerseSourceEditorSubsystem::GetProjectInfo() const
{
	FVerseSourceEditorProjectInfo Info;
	Info.ContentDirectory = GetActiveWorkspaceRoot();
	Info.bIsActive = !Info.ContentDirectory.IsEmpty();
	if (!Info.bIsActive)
	{
		return Info;
	}

	if (ISolarisEditorModule::IsModuleLoaded())
	{
		Info.Name = ISolarisEditorModule::Get().GetProjectName();
	}
	if (UE::VerseSourceEditorSubsystem::MakeVerseVirtualPath(Info.ContentDirectory, Info.RootPath))
	{
		Info.RootPath.RemoveFromEnd(TEXT("/"));
	}
	return Info;
}

TArray<FVerseWorkspaceFolderInfo> UVerseSourceEditorSubsystem::GetWorkspaceFolders() const
{
	TArray<FVerseWorkspaceFolderInfo> Folders;
	const FVerseSourceEditorProjectInfo Project = GetProjectInfo();
	if (!Project.bIsActive)
	{
		return Folders;
	}

	FString ContentRoot = FPaths::ConvertRelativePathToFull(Project.ContentDirectory);
	FPaths::NormalizeDirectoryName(ContentRoot);

	const int32 OwnPackageIndex = Folders.AddDefaulted();
	Folders[OwnPackageIndex].Path = Project.RootPath;
	for (const FVerseWorkspaceFolder& Folder : GetWorkspaceFolderSource())
	{
		FString AbsoluteDir;
		if (UE::VerseSourceEditorSubsystem::IsReadOnlyMountFolder(Folder, ContentRoot, AbsoluteDir))
		{
			FVerseWorkspaceFolderInfo& Mount = Folders.AddDefaulted_GetRef();
			Mount.Path = UE::VerseSourceEditorSubsystem::MakeMountPath(Folder.Name);
			Mount.VersePath = Folder.VersePath;
			Mount.bIsReadOnly = true;
		}
		else if (AbsoluteDir.Equals(ContentRoot, ESearchCase::IgnoreCase))
		{
			Folders[OwnPackageIndex].VersePath = Folder.VersePath;
		}
	}
	return Folders;
}

TArray<FVerseWorkspaceFolder> UVerseSourceEditorSubsystem::GetWorkspaceFolderSource() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (WorkspaceFoldersOverride.IsSet())
	{
		return WorkspaceFoldersOverride.GetValue();
	}
#endif
	return ISolarisEditorModule::IsModuleLoaded() ? ISolarisEditorModule::Get().GetWorkspaceFolders() : TArray<FVerseWorkspaceFolder>();
}

// The mounts the read tools reach besides the project's own package: every workspace folder (display name
// "<VRI> (<Name>)" -> absolute dir) except the ones that are, or sit under, the content root, whose files are
// already reachable through the Verse root ("").
TMap<FString, FString> UVerseSourceEditorSubsystem::GetReadOnlyMounts() const
{
	FString ContentRoot = FPaths::ConvertRelativePathToFull(GetActiveWorkspaceRoot());
	FPaths::NormalizeDirectoryName(ContentRoot);

	TMap<FString, FString> Mounts;
	for (const FVerseWorkspaceFolder& Folder : GetWorkspaceFolderSource())
	{
		FString AbsoluteDir;
		if (UE::VerseSourceEditorSubsystem::IsReadOnlyMountFolder(Folder, ContentRoot, AbsoluteDir))
		{
			Mounts.Add(UE::VerseSourceEditorSubsystem::MakeMountPath(Folder.Name), MoveTemp(AbsoluteDir));
		}
	}
	return Mounts;
}

// Raises a "no project is active." script error and returns false when no workspace root resolves (the host
// has published no project, and there is no test override). Every file tool calls this up front so a missing
// project is rejected with a consistent message before any other validation.
bool UVerseSourceEditorSubsystem::RequireActiveProject() const
{
	if (!GetActiveWorkspaceRoot().IsEmpty())
	{
		return true;
	}
	UKismetSystemLibrary::RaiseScriptError(TEXT("no project is active."));
	return false;
}

/**
 * Map a virtual Verse path -- a mounted package path, "/<project>/Sub/Foo.verse" for a file or
 * "/<project>/Sub" for a directory; "" denotes the project's Verse root -- to a normalized absolute
 * filesystem path, confined to the active project's Content folder (its Verse package root). Returns
 * false on any failure: a path under no mounted content root, a resolved path outside the project root
 * (e.g. "/Engine/..." or another plugin's content), or a symbolic link anywhere beneath the root.
 * Existence of the leaf is not checked. When bRaiseErrors, each failure raises a descriptive script
 * error; the read cascade passes false so a Content miss falls through to the workspace mounts, and takes
 * the message of a refused path (malformed, escaping the root, or symlinked) from OutRefusalMessage to
 * raise it itself when no mount serves the path either. Assumes an active project (callers check
 * RequireActiveProject).
 */
bool UVerseSourceEditorSubsystem::ResolveContentPath(
	const FString& VirtualPath,
	FString& OutAbsolutePath,
	bool bRaiseErrors,
	FString* OutRefusalMessage) const
{
	OutAbsolutePath.Reset();

	auto Refuse = [bRaiseErrors, OutRefusalMessage](FString Message) -> bool
	{
		if (bRaiseErrors)
		{
			UKismetSystemLibrary::RaiseScriptError(Message);
		}
		if (OutRefusalMessage != nullptr)
		{
			*OutRefusalMessage = MoveTemp(Message);
		}
		return false;
	};

	FString NormalizedRoot = FPaths::ConvertRelativePathToFull(GetActiveWorkspaceRoot());
	FPaths::NormalizeDirectoryName(NormalizedRoot);

	FString Combined;
	if (VirtualPath.IsEmpty())
	{
		// "" addresses the project's Verse root itself (a whole-tree SearchFiles, a root listing).
		Combined = NormalizedRoot;
	}
	else
	{
		// Map the mounted package path to a filesystem path. FPackageName replaces the mount prefix
		// ("/Game") with its content directory and appends the (empty) extension verbatim, so a file
		// token's ".verse" survives as ordinary path text and a directory token resolves to its
		// directory. A path under no mounted root is rejected here.
		if (!FPackageName::TryConvertLongPackageNameToFilename(VirtualPath, Combined, /*InExtension=*/ FString()))
		{
			if (bRaiseErrors)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("path is not under a mounted Verse content root: '%s'. The Verse root is "
						 "project-specific (not /Game); pass \"\" to address it, then build paths from a listing."),
					*VirtualPath));
			}
			return false;
		}
		// FPackageName yields a path relative to the engine binary dir; make it absolute before the
		// lexical containment compare below.
		Combined = FPaths::ConvertRelativePathToFull(Combined);
		FPaths::NormalizeDirectoryName(Combined);

		if (!FPaths::CollapseRelativeDirectories(Combined))
		{
			return Refuse(FString::Printf(TEXT("path is malformed: '%s'."), *VirtualPath));
		}
	}

	// Containment is intentionally case-insensitive: FPackageName's own mount matching is
	// case-insensitive, so a case-variant input resolves to the same file and must not be rejected as
	// out-of-root. Do not tighten this to case-sensitive (it would reject legitimate input).
	const bool bContained =
		Combined.Equals(NormalizedRoot, ESearchCase::IgnoreCase) ||
		Combined.StartsWith(NormalizedRoot + TEXT("/"), ESearchCase::IgnoreCase);
	if (!bContained)
	{
		return Refuse(FString::Printf(
			TEXT("path escapes the project's Verse content root: '%s'. Pass \"\" to address the "
				 "project's Verse root, then build paths from a listing."),
			*VirtualPath));
	}

	FString OffendingComponent;
	if (!UE::VerseSourceEditorSubsystem::ValidateNoSymlinkBeneathRoot(NormalizedRoot, Combined, OffendingComponent))
	{
		return Refuse(FString::Printf(
			TEXT("path contains a symbolic link at '%s'; symlinks are rejected anywhere in the "
				 "resolved path because they bypass lexical workspace containment."),
			*OffendingComponent));
	}

	OutAbsolutePath = MoveTemp(Combined);
	return true;
}

/**
 * Resolve a virtual Verse path for the edit tools: the project's Content only, confined and symlink-
 * rejected (see ResolveContentPath). Raises a script error and returns false on any failure. Existence
 * of the leaf is not checked (WriteFile/CreateDirectory create it).
 */
bool UVerseSourceEditorSubsystem::ResolveVersePath(
	const FString& VirtualPath,
	FString& OutAbsolutePath) const
{
	OutAbsolutePath.Reset();
	if (!RequireActiveProject())
	{
		return false;
	}
	return ResolveContentPath(VirtualPath, OutAbsolutePath, /*bRaiseErrors=*/ true);
}

/**
 * Resolve a read path with the cascade R1 (project Content) -> R2 (read-only workspace packages). R1 wins
 * when the Content translation exists on disk, so Content keeps precedence. A Content translation that is
 * missing on disk is held back because a read-only mount key can be a '/'-boundary prefix of the same path
 * (a linked package whose VRI extends the project mount, labeled that way by ListFiles/FileTree); R2 then
 * serves it when a mount key matches, following every workspace folder (including ones pointing at engine
 * source), relaxing the Content containment but still keeping the resolved path within the matched link dir.
 * A matched mount hands its candidate back whether or not it exists, and so does the Content translation
 * when no mount key matches, so the caller reports its precise "does not exist" for a missing leaf under
 * either. A Content path the resolver refused (malformed, escaping the root, symlinked) raises that refusal.
 * OutVirtualRootPrefix receives the virtual path the resolved location is addressed by, used to label
 * children when a directory is walked. Raises a script error only when every resolver misses.
 */
bool UVerseSourceEditorSubsystem::ResolveReadPath(
	const FString& VirtualPath,
	FString& OutAbsolutePath,
	FString& OutVirtualRootPrefix) const
{
	OutAbsolutePath.Reset();
	OutVirtualRootPrefix.Reset();

	if (!RequireActiveProject())
	{
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();
	auto ExistsOnDisk = [&FileManager](const FString& Absolute)
	{
		return FileManager.FileExists(*Absolute) || FileManager.DirectoryExists(*Absolute);
	};

	// R1: the project's own Content namespace If the path maps
	// under the Content mount and exists there it IS a Content path. A Content translation missing on disk
	// is only accepted after R2 declined it (see AcceptContentPath below), so the caller still reports its
	// precise "file/directory does not exist" for a missing leaf. Paths NOT under the Content mount (e.g.
	// "/Example.com/..." or "/vproject/...") fall through to the workspace package resolvers below.
	FString ContentAbsolute;
	FString ContentRefusal;
	const bool bIsContentPath = ResolveContentPath(VirtualPath, ContentAbsolute, /*bRaiseErrors=*/ false, &ContentRefusal);
	auto AcceptContentPath = [&]() -> bool
	{
		// "" is labeled by the Content mount's virtual path (the project's Verse root); a non-empty
		// input is already its own virtual address.
		FString RootPrefix;
		if (VirtualPath.IsEmpty() && UE::VerseSourceEditorSubsystem::MakeVerseVirtualPath(ContentAbsolute, RootPrefix))
		{
			RootPrefix.RemoveFromEnd(TEXT("/"));
			OutVirtualRootPrefix = MoveTemp(RootPrefix);
		}
		else
		{
			OutVirtualRootPrefix = VirtualPath;
		}
		OutAbsolutePath = MoveTemp(ContentAbsolute);
		return true;
	};
	if (bIsContentPath && ExistsOnDisk(ContentAbsolute))
	{
		return AcceptContentPath();
	}

	FString CleanVirtual = VirtualPath;
	CleanVirtual.RemoveFromEnd(TEXT("/"));

	// R2: follow the read-only workspace packages (folder display name "<VRI> (<Name>)" -> dir). The
	// key is matched as an OPAQUE prefix at a '/' boundary (it contains spaces, parens, and the VRI's own
	// '/', so it is never split); longest-key match wins, so a more specific package is preferred.
	const TMap<FString, FString> Links = GetReadOnlyMounts();
	const FString* BestDir = nullptr;
	int32 BestKeyLength = -1;
	FString BestRemainder;
	for (const TPair<FString, FString>& Link : Links)
	{
		const FString& DisplayName = Link.Key;
		FString Remainder;
		if (CleanVirtual.Equals(DisplayName, ESearchCase::CaseSensitive))
		{
			Remainder = FString();
		}
		else if (CleanVirtual.StartsWith(DisplayName + TEXT("/"), ESearchCase::CaseSensitive))
		{
			Remainder = CleanVirtual.RightChop(DisplayName.Len() + 1);
		}
		else
		{
			continue;
		}
		if (DisplayName.Len() > BestKeyLength)
		{
			BestKeyLength = DisplayName.Len();
			BestDir = &Link.Value;
			BestRemainder = MoveTemp(Remainder);
		}
	}
	if (BestDir != nullptr)
	{
		FString Candidate = BestRemainder.IsEmpty()
			? *BestDir
			: FPaths::Combine(*BestDir, BestRemainder);
		FPaths::NormalizeDirectoryName(Candidate);
		// Contain within the link dir: '..' may not climb above the resolved link target, and a symlinked
		// component beneath it would bypass that containment exactly as one under Content would (see
		// ResolveContentPath). The link dir itself is legitimately outside the project, so it is the root
		// of the symlink check rather than a component of it. Existence is left to the caller, whose
		// "file/directory does not exist" names the missing leaf.
		FString OffendingComponent;
		if (FPaths::CollapseRelativeDirectories(Candidate)
			&& (Candidate.Equals(*BestDir, ESearchCase::IgnoreCase)
				|| Candidate.StartsWith(*BestDir + TEXT("/"), ESearchCase::IgnoreCase))
			&& UE::VerseSourceEditorSubsystem::ValidateNoSymlinkBeneathRoot(*BestDir, Candidate, OffendingComponent))
		{
			OutAbsolutePath = MoveTemp(Candidate);
			OutVirtualRootPrefix = CleanVirtual;
			return true;
		}
	}

	if (bIsContentPath)
	{
		return AcceptContentPath();
	}

	if (!ContentRefusal.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(ContentRefusal);
		return false;
	}

	UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("path did not resolve under the project's Content or the read-only workspace packages: '%s'. "
			 "Pass \"\" to list the Verse root, then build paths from a listing."),
		*VirtualPath));
	return false;
}

/**
 * Walk the Verse virtual filesystem rooted at RootPath, invoking Visitor for every node whose full
 * virtual path matches Glob. "" is the synthetic root: the project's Content and every package the
 * workspace links to are mounts (top-level subfolders), so ListFiles and SearchFiles see one identical
 * tree. A non-empty RootPath addresses a specific mount or subdirectory. Visit order is alphabetical
 * within each directory, parents before children (pre-order DFS). The Visitor receives the node's absolute
 * filesystem path (for I/O) and its virtual Verse path (for reporting back to the caller).
 *
 * @param Glob        Optional wildcard ('*' / '?' plus '**' for any-depth), matched against each node's
 *                    full virtual path (the same path the Visitor is handed). A leading '/' is optional.
 *                    Empty matches all nodes.
 * @param MaxDepth    Maximum descent depth (a top-level mount is depth 0). 0 means unlimited.
 * @param bShowHidden  If false, skip entries whose leaf name starts with '.'.
 * @return            True on successful traversal, false if the root could not be resolved or the
 *                    visitor requested an early stop.
 *
 * Symlinked entries are skipped, matching the resolvers' rejection of them: they escape the lexical
 * containment the mounts are confined by, and a directory link can cycle an unlimited-depth walk.
 */
bool UVerseSourceEditorSubsystem::WalkMatchingNodes(
	const FString& RootPath,
	const FString& Glob,
	int32 MaxDepth,
	bool bShowHidden,
	UVerseSourceEditorSubsystem::FNodeVisitor Visitor) const
{
	if (!RequireActiveProject())
	{
		return false;
	}

	IFileManager& FileManager = IFileManager::Get();

	// Glob is matched against a node's full virtual path, split on '/'. CullEmpty drops the optional
	// leading '/' so a pasted "/Pkg/..." listing path and a bare "Pkg/..." both anchor the same way.
	TArray<FString> GlobSegments;
	if (!Glob.IsEmpty())
	{
		Glob.ParseIntoArray(GlobSegments, TEXT("/"), /*InCullEmpty=*/ true);
	}
	const bool bMatchAll = GlobSegments.Num() == 0;

	bool bStopped = false;

	struct FEntry
	{
		FString Leaf;
		FFileStatData Stat;
	};

	TFunction<void(const FString&, const FString&, const FString&, int32, const TArray<FString>&)> Walk;
	Walk = [&](const FString& VirtualPrefix, const FString& AbsoluteParent, const FString& RelativeParent, int32 Depth,
		const TArray<FString>& PathSegments) -> void
	{
		TArray<FEntry> Entries;
		FileManager.IterateDirectoryStat(*AbsoluteParent,
			[&Entries, bShowHidden](const TCHAR* Filename, const FFileStatData& Stat) -> bool
			{
				FString Leaf = FPaths::GetCleanFilename(Filename);
				if (!bShowHidden && UE::VerseSourceEditorSubsystem::IsHiddenLeaf(Leaf))
				{
					return true;
				}
				Entries.Add({ MoveTemp(Leaf), Stat });
				return true;
			});

		Entries.Sort([](const FEntry& A, const FEntry& B) { return A.Leaf < B.Leaf; });

		for (const FEntry& Entry : Entries)
		{
			if (bStopped)
			{
				return;
			}

			FString ChildRelativePath = RelativeParent.IsEmpty()
				? Entry.Leaf
				: RelativeParent + TEXT('/') + Entry.Leaf;

			const FString ChildAbsolutePath = FPaths::Combine(AbsoluteParent, Entry.Leaf);

			// A symlink bypasses the lexical containment the resolvers rely on, and a directory link can
			// cycle a walk that is otherwise depth-unlimited, so a linked entry is neither reported nor
			// descended into. Skipped rather than raised: one stray link must not fail a whole listing.
			if (FileManager.IsSymlink(*ChildAbsolutePath))
			{
				UE_LOGF(LogVerseSourceEditorSubsystem, Verbose, "Skipping symlinked entry '%ls'.", *ChildAbsolutePath);
				continue;
			}

			TArray<FString> ChildSegments = PathSegments;
			ChildSegments.Add(Entry.Leaf);

			const bool bMatches = bMatchAll
				|| UE::VerseSourceEditorSubsystem::MatchGlobSegments(GlobSegments, ChildSegments);
			if (bMatches)
			{
				const FString ChildVirtual = VirtualPrefix + TEXT('/') + ChildRelativePath;
				if (!Visitor(ChildAbsolutePath, ChildVirtual, Entry.Stat))
				{
					bStopped = true;
					return;
				}
			}

			if (Entry.Stat.bIsDirectory && (MaxDepth == 0 || Depth + 1 < MaxDepth))
			{
				Walk(VirtualPrefix, ChildAbsolutePath, ChildRelativePath, Depth + 1, ChildSegments);
			}
		}
	};

	// Emit one top-level mount -- the project's own package, or a linked package -- as a directory entry
	// and, when depth allows, descend into it. The display name is the virtual path the mount is addressed
	// by; a linked package's carries the VRI's '/'s, so it is split for the glob match but never split
	// during resolution. Children are labeled under the display name, so the reported path and the path a
	// glob matches against are the same string.
	auto EmitMount = [&](const FString& DisplayName, const FString& AbsoluteDir) -> void
	{
		if (bStopped)
		{
			return;
		}
		const FFileStatData Stat = FileManager.GetStatData(*AbsoluteDir);
		if (!Stat.bIsValid || !Stat.bIsDirectory)
		{
			return;
		}
		TArray<FString> MountSegments;
		DisplayName.ParseIntoArray(MountSegments, TEXT("/"), /*InCullEmpty=*/ true);
		if (bMatchAll || UE::VerseSourceEditorSubsystem::MatchGlobSegments(GlobSegments, MountSegments))
		{
			if (!Visitor(AbsoluteDir, DisplayName, Stat))
			{
				bStopped = true;
				return;
			}
		}
		if (MaxDepth == 0 || 1 < MaxDepth)
		{
			Walk(DisplayName, AbsoluteDir, FString(), 1, MountSegments);
		}
	};

	// The synthetic Verse root ("") is a virtual filesystem: the project's Content and every package the
	// workspace links to are mounts (top-level subfolders). ListFiles and SearchFiles walk this identical
	// tree, so a file's reported virtual path and the path a glob matches against are the same everywhere.
	if (RootPath.IsEmpty())
	{
		FString ContentRoot;
		FString ContentPackagePath;
		if (ResolveContentPath(FString(), ContentRoot, /*bRaiseErrors=*/ false)
			&& UE::VerseSourceEditorSubsystem::MakeVerseVirtualPath(ContentRoot, ContentPackagePath))
		{
			ContentPackagePath.RemoveFromEnd(TEXT("/"));
			EmitMount(ContentPackagePath, ContentRoot);
		}

		for (const TPair<FString, FString>& Link : GetReadOnlyMounts())
		{
			if (bStopped)
			{
				break;
			}
			EmitMount(Link.Key, Link.Value);
		}

		return !bStopped;
	}

	// A specific mount or subdirectory: resolve it (Content first, then the read-only workspace packages)
	// and list its children, each labeled by its full virtual path.
	FString AbsoluteRoot;
	FString RootPackagePath;
	if (!ResolveReadPath(RootPath, AbsoluteRoot, RootPackagePath))
	{
		return false;
	}
	if (!FileManager.DirectoryExists(*AbsoluteRoot))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("directory does not exist: '%s'."), *RootPath));
		return false;
	}
	RootPackagePath.RemoveFromEnd(TEXT("/"));

	TArray<FString> RootSegments;
	RootPackagePath.ParseIntoArray(RootSegments, TEXT("/"), /*InCullEmpty=*/ true);
	Walk(RootPackagePath, AbsoluteRoot, FString(), 0, RootSegments);

	return !bStopped;
}

#if WITH_DEV_AUTOMATION_TESTS
void UVerseSourceEditorSubsystem::SetWorkspaceRootOverrideForTesting(const FString& Root)
{
	if (Root.IsEmpty())
	{
		WorkspaceRootOverride.Reset();
		return;
	}
	FString Normalized = Root;
	FPaths::NormalizeDirectoryName(Normalized);
	WorkspaceRootOverride = MoveTemp(Normalized);
}

void UVerseSourceEditorSubsystem::SetWorkspaceFoldersOverrideForTesting(TOptional<TArray<FVerseWorkspaceFolder>> Folders)
{
	WorkspaceFoldersOverride = MoveTemp(Folders);
}
#endif

TArray<FVerseSearchMatch> UVerseSourceEditorSubsystem::SearchFiles(
	const FString& Pattern,
	bool bRegex,
	bool bCaseSensitive,
	const FString& PathGlob,
	TOptional<int32> MaxResults) const
{
	if (!RequireActiveProject())
	{
		return {};
	}

	if (Pattern.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Pattern must not be empty."));
		return {};
	}

	// The matcher only ever sees one line at a time and SplitLines strips the terminators, so a pattern
	// carrying one could never match anything and empty result would read as "no matches found".
	if (Pattern.Contains(TEXT("\n")) || Pattern.Contains(TEXT("\r")))
	{
		UKismetSystemLibrary::RaiseScriptError(
			TEXT("Pattern must not contain a line break; a match cannot span lines."));
		return {};
	}

	if (MaxResults.IsSet() && MaxResults.GetValue() < 1)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MaxResults must be >= 1 when set (omit it for unlimited)."));
		return {};
	}
	const int32 MaxResultCount = MaxResults.Get(0);

	// Compile the per-line matcher once. ICU regex compilation is the expensive part and must not happen
	// per line.
	//
	// The expression comes from the caller and ICU's matcher backtracks, so a pattern along the lines
	// of "(a+)+$" can spin the game thread on a single line for effectively unbounded time. It cannot be
	// bounded here: FRegexPattern / FRegexMatcher expose no time or step limit and ICURegex.cpp never calls
	// uregex_setTimeLimit, so ICU runs with its unlimited default. Capping line length or result count does
	// not help, as the blow-up is exponential in a short line. Revisit once the engine can limit a match;
	// UVerseSourceEditorSubsystem::SearchFiles and USessionToolset::GetClientLogEntries are both exposed this way.
	TFunction<UE::VerseSourceEditorSubsystem::FLineMatch(FStringView)> FindMatchInLine;
	if (bRegex)
	{
		const TSharedRef<FRegexPattern> Compiled = MakeShared<FRegexPattern>(
			Pattern,
			bCaseSensitive ? ERegexPatternFlags::None : ERegexPatternFlags::CaseInsensitive);

		// ICU compiles nothing when the expression is ill-formed, and such a pattern can never match, so the
		// search would otherwise read as "no matches found".
		if (!Compiled->IsValid())
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' is not a valid regular expression."), *Pattern));
			return {};
		}

		FindMatchInLine = [Compiled](FStringView Line)
		{
			return UE::VerseSourceEditorSubsystem::FindFirstMatch(Line, *Compiled);
		};
	}
	else
	{
		const ESearchCase::Type SearchCase = bCaseSensitive ? ESearchCase::CaseSensitive : ESearchCase::IgnoreCase;
		FindMatchInLine = [Pattern, SearchCase](FStringView Line)
		{
			return UE::VerseSourceEditorSubsystem::FindFirstMatch(Line, FStringView(Pattern), SearchCase);
		};
	}

	TArray<FVerseSearchMatch> Matches;
	bool bZeroWidthMatch = false;

	WalkMatchingNodes(
		/*RootPath=*/ TEXT(""),
		/*Glob=*/ PathGlob,
		/*MaxDepth=*/ 0,
		/*bShowHidden=*/ false,
		[&](const FString& AbsolutePath, const FString& VirtualPath, const FFileStatData& Stat) -> bool
		{
			if (Stat.bIsDirectory)
			{
				return true;
			}

			// VerseSourceEditorSubsystem searches .verse files only.
			if (!UE::VerseSourceEditorSubsystem::IsVerseFilePath(AbsolutePath))
			{
				return true;
			}

			if (Stat.FileSize > UE::VerseSourceEditorSubsystem::SearchMaxFileBytes)
			{
				UE_LOGF(LogVerseSourceEditorSubsystem, Verbose,
					"SearchFiles: skipping '%ls' (size %lld exceeds %lld byte cap).",
					*VirtualPath, Stat.FileSize, UE::VerseSourceEditorSubsystem::SearchMaxFileBytes);
				return true;
			}

			FString Decoded;
			if (!FFileHelper::LoadFileToString(Decoded, *AbsolutePath))
			{
				UE_LOGF(LogVerseSourceEditorSubsystem, Verbose,
					"SearchFiles: could not read '%ls'; skipped.", *VirtualPath);
				return true;
			}

			TArray<FString> Lines;
			UE::VerseSourceEditorSubsystem::SplitLines(Decoded, Lines);

			for (int32 LineIndex = 0; LineIndex < Lines.Num(); ++LineIndex)
			{
				const UE::VerseSourceEditorSubsystem::FLineMatch LineMatch = FindMatchInLine(Lines[LineIndex]);
				if (LineMatch.Start == INDEX_NONE)
				{
					continue;
				}

				// A zero-width match (an expression that can match the empty string, e.g. "/x*/" or a
				// bare lookahead) selects no text, and its span would round-trip into ReadFile as an
				// empty read or into WriteFile as an insertion where the caller meant a replacement.
				// Report the pattern rather than hand back a span that means nothing.
				if (LineMatch.End <= LineMatch.Start)
				{
					UKismetSystemLibrary::RaiseScriptError(FString::Printf(
						TEXT("Pattern '%s' matched no characters in '%s' at line %d. Use an expression that matches at least one character."),
						*Pattern, *VirtualPath, LineIndex));
					bZeroWidthMatch = true;
					return false;
				}

				FVerseSearchMatch& Match = Matches.AddDefaulted_GetRef();
				Match.FilePath = VirtualPath;
				// FLineMatch is already a 0-based half-open [Start, End) span, matching the toolset's
				// 0-indexed end-exclusive convention; copy it directly.
				Match.Span.StartLine = LineIndex;
				Match.Span.EndLine = LineIndex;
				Match.Span.StartCharacter = LineMatch.Start;
				Match.Span.EndCharacter = LineMatch.End;
				Match.LineText = Lines[LineIndex];

				if (MaxResultCount > 0 && Matches.Num() >= MaxResultCount)
				{
					return false;
				}
			}

			return true;
		});

	if (bZeroWidthMatch)
	{
		return {};
	}

	return Matches;
}

TArray<FVerseFileEntry> UVerseSourceEditorSubsystem::ListFiles(const FString& Path, bool bRecursive) const
{
	if (!RequireActiveProject())
	{
		return {};
	}

	TArray<FVerseFileEntry> Entries;

	// WalkMatchingNodes handles the "directory does not exist" error, hidden-leaf filtering, and
	// deterministic ordering (pre-order DFS, alphabetical within each directory). Each entry's Name is its
	// full virtual Verse path (e.g. "/Game/Sub/c.verse"). MaxDepth 1 visits immediate children only; 0 is
	// unlimited.
	WalkMatchingNodes(
		/*RootPath=*/ Path,
		/*Glob=*/ TEXT(""),
		/*MaxDepth=*/ bRecursive ? 0 : 1,
		/*bShowHidden=*/ false,
		[&Entries](const FString& AbsolutePath, const FString& VirtualPath, const FFileStatData& Stat) -> bool
		{
			// .verse files and directories only; other files are not part of the Verse surface.
			if (!Stat.bIsDirectory && !UE::VerseSourceEditorSubsystem::IsVerseFilePath(AbsolutePath))
			{
				return true;
			}

			FVerseFileEntry& Entry = Entries.AddDefaulted_GetRef();
			Entry.Name = VirtualPath;
			Entry.Type = Stat.bIsDirectory ? EVerseFileEntryType::Directory : EVerseFileEntryType::File;
			return true;
		});

	return Entries;
}

FString UVerseSourceEditorSubsystem::FileTree(const FString& Path, TOptional<int32> MaxDepth) const
{
	if (!RequireActiveProject())
	{
		return FString();
	}

	if (MaxDepth.IsSet() && MaxDepth.GetValue() < 1)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MaxDepth must be >= 1 when set (omit it for unlimited)."));
		return FString();
	}

	struct FTreeNode
	{
		FString Label;
		int32 ParentIndex = INDEX_NONE;
		int32 Depth = 1;
		bool bIsDirectory = false;
		bool bIsRendered = false;
	};
	TArray<FTreeNode> Nodes;

	struct FOpenDirectory
	{
		FString PathPrefix;
		FString AbsolutePath;
		int32 NodeIndex = INDEX_NONE;
	};
	TArray<FOpenDirectory> OpenDirectories;

	const bool bIsSyntheticRoot = Path.IsEmpty();
	const int32 WalkDepth = MaxDepth.Get(0);
	const bool bWalked = WalkMatchingNodes(
		/*RootPath=*/ Path,
		/*Glob=*/ TEXT(""),
		/*MaxDepth=*/ WalkDepth,
		/*bShowHidden=*/ false,
		[&Nodes, &OpenDirectories, bIsSyntheticRoot, WalkDepth](const FString& AbsolutePath, const FString& VirtualPath, const FFileStatData& Stat) -> bool
		{
			if (!Stat.bIsDirectory && !UE::VerseSourceEditorSubsystem::IsVerseFilePath(AbsolutePath))
			{
				return true;
			}

			while (!OpenDirectories.IsEmpty() && !(VirtualPath.StartsWith(OpenDirectories.Last().PathPrefix) && FPaths::GetPath(AbsolutePath) == OpenDirectories.Last().AbsolutePath))
			{
				OpenDirectories.Pop(EAllowShrinking::No);
			}

			FTreeNode& Node = Nodes.AddDefaulted_GetRef();
			Node.bIsDirectory = Stat.bIsDirectory;
			if (!OpenDirectories.IsEmpty())
			{
				Node.ParentIndex = OpenDirectories.Last().NodeIndex;
				Node.Depth = Nodes[Node.ParentIndex].Depth + 1;
				Node.Label = VirtualPath.RightChop(OpenDirectories.Last().PathPrefix.Len());
			}
			else
			{
				Node.Label = bIsSyntheticRoot ? VirtualPath : FPaths::GetCleanFilename(VirtualPath);
			}

			const bool bIsPackage = bIsSyntheticRoot && Node.ParentIndex == INDEX_NONE;
			if (Stat.bIsDirectory && !bIsPackage && Node.Depth == WalkDepth)
			{
				Node.bIsRendered = UE::VerseSourceEditorSubsystem::ContainsVerseFile(AbsolutePath);
			}

			if (Stat.bIsDirectory)
			{
				OpenDirectories.Add({ VirtualPath + TEXT('/'), AbsolutePath, Nodes.Num() - 1 });
			}
			return true;
		});

	if (!bWalked)
	{
		return FString();
	}

	for (int32 Index = Nodes.Num() - 1; Index >= 0; --Index)
	{
		FTreeNode& Node = Nodes[Index];
		const bool bIsPackage = bIsSyntheticRoot && Node.ParentIndex == INDEX_NONE;
		if (!Node.bIsDirectory || bIsPackage)
		{
			Node.bIsRendered = true;
		}
		if (Node.bIsRendered && Node.ParentIndex != INDEX_NONE)
		{
			Nodes[Node.ParentIndex].bIsRendered = true;
		}
	}

	TArray<TArray<int32>> Children;
	Children.SetNum(Nodes.Num());
	TArray<int32> RootChildren;
	int32 DirectoryCount = 0;
	int32 FileCount = 0;
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		if (!Nodes[Index].bIsRendered)
		{
			continue;
		}
		const int32 ParentIndex = Nodes[Index].ParentIndex;
		(ParentIndex == INDEX_NONE ? RootChildren : Children[ParentIndex]).Add(Index);
		if (Nodes[Index].bIsDirectory)
		{
			++DirectoryCount;
		}
		else
		{
			++FileCount;
		}
	}

	const TCHAR* const MiddleBranch = TEXT("\u251C\u2500\u2500 ");
	const TCHAR* const LastBranch = TEXT("\u2514\u2500\u2500 ");
	const TCHAR* const ContinuedIndent = TEXT("\u2502   ");
	const TCHAR* const BlankIndent = TEXT("    ");

	// The walk visits siblings by name; a stable sort keeps that order among the files and among the directories.
	auto FilesFirst = [&Nodes](int32 A, int32 B) { return !Nodes[A].bIsDirectory && Nodes[B].bIsDirectory; };
	RootChildren.StableSort(FilesFirst);
	for (TArray<int32>& Siblings : Children)
	{
		Siblings.StableSort(FilesFirst);
	}

	// Advances Index to the end of the chain of single-entry directories it starts, returning the chain's joined label.
	auto JoinSingleEntryChain = [&Nodes, &Children](int32& Index) -> FString
	{
		FString Label = Nodes[Index].Label;
		while (Nodes[Index].bIsDirectory && Children[Index].Num() == 1)
		{
			Index = Children[Index][0];
			Label += TEXT('/');
			Label += Nodes[Index].Label;
		}
		return Label;
	};

	FString Tree;
	TFunction<void(const TArray<int32>&, const FString&)> RenderChildren;
	RenderChildren = [&Tree, &Nodes, &Children, &RenderChildren, &JoinSingleEntryChain, MiddleBranch, LastBranch, ContinuedIndent, BlankIndent](
		const TArray<int32>& Siblings, const FString& Indent) -> void
	{
		for (int32 SiblingIndex = 0; SiblingIndex < Siblings.Num(); ++SiblingIndex)
		{
			const bool bIsLastSibling = SiblingIndex == Siblings.Num() - 1;
			int32 Index = Siblings[SiblingIndex];
			const FString Label = JoinSingleEntryChain(Index);

			Tree += Indent;
			Tree += bIsLastSibling ? LastBranch : MiddleBranch;
			Tree += Label;
			Tree += Nodes[Index].bIsDirectory ? TEXT("/\n") : TEXT("\n");

			if (Nodes[Index].bIsDirectory)
			{
				RenderChildren(Children[Index], Indent + (bIsLastSibling ? BlankIndent : ContinuedIndent));
			}
		}
	};

	for (int32 RootIndex : RootChildren)
	{
		Tree += JoinSingleEntryChain(RootIndex);
		Tree += Nodes[RootIndex].bIsDirectory ? TEXT("/\n") : TEXT("\n");
		if (Nodes[RootIndex].bIsDirectory)
		{
			RenderChildren(Children[RootIndex], FString());
		}
	}

	if (!Tree.IsEmpty())
	{
		Tree += TEXT('\n');
	}
	Tree += FString::Printf(TEXT("%d %s, %d %s"),
		DirectoryCount, DirectoryCount == 1 ? TEXT("directory") : TEXT("directories"),
		FileCount, FileCount == 1 ? TEXT("file") : TEXT("files"));
	return Tree;
}

FString UVerseSourceEditorSubsystem::ReadFile(
	const FString& Path,
	TOptional<FVerseSourceSpan> Span) const
{
	FString AbsolutePath;
	FString VirtualRootPrefix;
	if (!RequireActiveProject()
		|| UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(Path)
		|| !ResolveReadPath(Path, AbsolutePath, VirtualRootPrefix))
	{
		return {};
	}

	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.DirectoryExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("path is a directory, not a file: '%s'."), *Path));
		return {};
	}
	if (!FileManager.FileExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("file does not exist: '%s'."), *Path));
		return {};
	}

	const int64 FileSize = FileManager.FileSize(*AbsolutePath);
	if (FileSize > UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' exceeds the %lld-byte size cap (size %lld)."),
			*Path, UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes, FileSize));
		return {};
	}

	FString Decoded;
	if (!FFileHelper::LoadFileToString(Decoded, *AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("could not read '%s'."), *Path));
		return {};
	}

	// Whole-file mode: LF-normalized, with no trailing newline (SplitLines treats line breaks as terminators).
	if (!Span.IsSet())
	{
		TArray<FString> Lines;
		UE::VerseSourceEditorSubsystem::SplitLines(Decoded, Lines);
		return FString::Join(Lines, TEXT("\n"));
	}

	// Span mode: resolve the half-open [start, end) span against the LF-normalized text and slice it.
	// Spans are reported by SearchFiles (and round-tripped here) against LF-normalized content, so normalize
	// before locating offsets. Out-of-range positions clamp (lenient, as a read).
	UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(Decoded);

	const FVerseSourceSpan& Region = Span.GetValue();
	int32 StartOffset = 0;
	int32 EndOffset = 0;
	FString Unused;
	UE::VerseSourceEditorSubsystem::LocateOffset(Decoded, Region.StartLine, Region.StartCharacter, /*bAllowClamp=*/ true, StartOffset, Unused);
	UE::VerseSourceEditorSubsystem::LocateOffset(Decoded, Region.EndLine, Region.EndCharacter, /*bAllowClamp=*/ true, EndOffset, Unused);

	// An empty slice is reported rather than returned. A span object whose fields never bound (all
	// left at their 0 defaults) is indistinguishable here from one that asked for an empty range, and
	// an empty string reads back to the caller as an empty region -- which invites an identical retry.
	if (EndOffset <= StartOffset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("span (line %d, character %d)..(line %d, character %d) selects an empty region in '%s'."),
			Region.StartLine, Region.StartCharacter, Region.EndLine, Region.EndCharacter, *Path));
		return {};
	}

	return Decoded.Mid(StartOffset, EndOffset - StartOffset);
}

void UVerseSourceEditorSubsystem::WriteFile(
	const FString& Path,
	const FString& Content,
	TOptional<FVerseSourceSpan> Span,
	bool bCreateIfMissing)
{
	FString AbsolutePath;
	if (!RequireActiveProject()
		|| UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(Path)
		|| !ResolveVersePath(Path, AbsolutePath))
	{
		return;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.DirectoryExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("path is a directory, not a file: '%s'."), *Path));
		return;
	}

	const bool bFileExists = FileManager.FileExists(*AbsolutePath);
	const bool bWholeFileMode = !Span.IsSet();
	// An end-of-file append (zero-width or not) is requested by a span whose start line is the -1
	// sentinel. Appending to a not-yet-existing file behaves like a whole-file write: it creates the
	// file with Content (subject to bCreateIfMissing). Appending to an existing file flows through the
	// span branch below, where LocateOffset resolves the sentinel to end-of-file (a raw concatenation).
	const bool bAppendAtEof = Span.IsSet() && Span.GetValue().StartLine == -1;

	// Normalize incoming content to LF; WriteFile guarantees LF line endings in the saved file.
	FString NormalizedContent = Content;
	UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(NormalizedContent);

	FString FinalContent;

	if (bWholeFileMode || (bAppendAtEof && !bFileExists))
	{
		if (!bFileExists && !bCreateIfMissing)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("file does not exist: '%s'. Set bCreateIfMissing=true to create it."),
				*Path));
			return;
		}
		FinalContent = MoveTemp(NormalizedContent);
	}
	else
	{
		if (!bFileExists)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("file does not exist (span replacement requires an existing file): '%s'."),
				*Path));
			return;
		}

		const int64 FileSize = FileManager.FileSize(*AbsolutePath);
		if (FileSize > UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' exceeds the %lld-byte size cap (size %lld)."),
				*Path, UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes, FileSize));
			return;
		}

		FString OriginalContent;
		if (!FFileHelper::LoadFileToString(OriginalContent, *AbsolutePath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("could not read '%s' for span replacement."), *Path));
			return;
		}

		// Resolve the half-open [start, end) span against the LF-normalized text (SearchFiles reports spans
		// against LF-normalized content, so normalize before locating offsets). Strict: any position
		// past EOF / past end-of-line is rejected rather than clamped.
		UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(OriginalContent);

		const FVerseSourceSpan& Region = Span.GetValue();
		int32 StartOffset = 0;
		int32 EndOffset = 0;
		FString LocateError;
		if (!UE::VerseSourceEditorSubsystem::LocateOffset(OriginalContent, Region.StartLine, Region.StartCharacter,
			/*bAllowClamp=*/ false, StartOffset, LocateError))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("span start %s."), *LocateError));
			return;
		}
		if (!UE::VerseSourceEditorSubsystem::LocateOffset(OriginalContent, Region.EndLine, Region.EndCharacter,
			/*bAllowClamp=*/ false, EndOffset, LocateError))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("span end %s."), *LocateError));
			return;
		}
		if (EndOffset < StartOffset)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("span end (line %d, character %d) is before its start (line %d, character %d)."),
				Region.EndLine, Region.EndCharacter, Region.StartLine, Region.StartCharacter));
			return;
		}

		FinalContent = OriginalContent.Left(StartOffset) + NormalizedContent + OriginalContent.RightChop(EndOffset);
	}

	if (!bFileExists && bCreateIfMissing)
	{
		const FString ParentDir = FPaths::GetPath(AbsolutePath);
		if (!ParentDir.IsEmpty() && !FileManager.DirectoryExists(*ParentDir))
		{
			if (!FileManager.MakeDirectory(*ParentDir, /*Tree=*/ true))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("could not create parent directory '%s'."), *ParentDir));
				return;
			}
		}
	}

	if (!FFileHelper::SaveStringToFile(
		FinalContent,
		*AbsolutePath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("failed to write '%s'."), *Path));
		return;
	}

	// A newly-created file changes the package's file set; announce it so the next build compiles it.
	if (!bFileExists)
	{
		UE::VerseSourceEditorSubsystem::NotifyAssetRegistryOfVerseFile(AbsolutePath, /*bCreated=*/ true);
	}

	return;
}

int32 UVerseSourceEditorSubsystem::Replace(
	const FString& Path,
	const FString& OldString,
	const FString& NewString,
	bool bReplaceAll)
{
	if (!RequireActiveProject())
	{
		return 0;
	}

	if (OldString.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("OldString must not be empty."));
		return 0;
	}

	if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(Path))
	{
		return 0;
	}

	FString AbsolutePath;
	if (!ResolveVersePath(Path, AbsolutePath))
	{
		return 0;
	}

	IFileManager& FileManager = IFileManager::Get();
	if (FileManager.DirectoryExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("path is a directory, not a file: '%s'."), *Path));
		return 0;
	}
	if (!FileManager.FileExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("file does not exist: '%s'."), *Path));
		return 0;
	}

	const int64 FileSize = FileManager.FileSize(*AbsolutePath);
	if (FileSize > UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' exceeds the %lld-byte size cap (size %lld)."),
			*Path, UE::VerseSourceEditorSubsystem::ReadFileMaxFileBytes, FileSize));
		return 0;
	}

	FString Buffer;
	if (!FFileHelper::LoadFileToString(Buffer, *AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("could not read '%s'."), *Path));
		return 0;
	}

	// Normalize the whole file to LF up front, matching WriteFile; .verse source is LF. With the buffer
	// and OldString/NewString all LF, matching is a plain exact-substring search.
	UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(Buffer);

	FString NormalizedOldString = OldString;
	UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(NormalizedOldString);

	FString NormalizedNewString = NewString;
	UE::VerseSourceEditorSubsystem::NormalizeToLineFeeds(NormalizedNewString);

	// Compared after normalization, so strings differing only in line endings count as identical.
	if (NormalizedNewString.Equals(NormalizedOldString, ESearchCase::CaseSensitive))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("NewString is identical to OldString; '%s' was not modified."), *Path));
		return 0;
	}

	const int32 FirstMatchStart =
		Buffer.Find(NormalizedOldString, ESearchCase::CaseSensitive, ESearchDir::FromStart, 0);
	if (FirstMatchStart == INDEX_NONE)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("OldString not found in '%s'; the file was not modified."), *Path));
		return 0;
	}

	int32 ReplacedCount = 0;
	if (bReplaceAll)
	{
		// Every occurrence, non-overlapping and left-to-right; replacement text is not re-scanned.
		ReplacedCount = Buffer.ReplaceInline(*NormalizedOldString, *NormalizedNewString, ESearchCase::CaseSensitive);
	}
	else
	{
		// Single-occurrence: OldString must be unique. Scan from FirstMatchStart + 1 (not + Len) so
		// overlapping occurrences also count as multiple.
		const int32 SecondMatchStart =
			Buffer.Find(NormalizedOldString, ESearchCase::CaseSensitive, ESearchDir::FromStart, FirstMatchStart + 1);
		if (SecondMatchStart != INDEX_NONE)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("OldString matches multiple locations in '%s'; add more context to "
					 "disambiguate. The file was not modified."),
				*Path));
			return 0;
		}

		const int32 BufferLength = Buffer.Len();
		const int32 OldStringLength = NormalizedOldString.Len();
		FString NewBuffer;
		NewBuffer.Reserve(BufferLength - OldStringLength + NormalizedNewString.Len());
		NewBuffer.AppendChars(*Buffer, FirstMatchStart);
		NewBuffer += NormalizedNewString;
		NewBuffer.AppendChars(
			*Buffer + FirstMatchStart + OldStringLength,
			BufferLength - FirstMatchStart - OldStringLength);
		Buffer = MoveTemp(NewBuffer);
		ReplacedCount = 1;
	}

	if (!FFileHelper::SaveStringToFile(
		Buffer,
		*AbsolutePath,
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("failed to write '%s'."), *Path));
		return 0;
	}

	return ReplacedCount;
}

// =============================================================================
// Filesystem mutation tools.
//
// Shared shape: validate first (workspace containment, symlinks, Verse-only file/subtree rules,
// source-exists / dest-doesn't-exist where applicable), then perform the single I/O operation and
// announce any affected .verse files to the asset registry.
// =============================================================================

void UVerseSourceEditorSubsystem::Delete(
	const FString& Path,
	bool bRecursive)
{
	if (!RequireActiveProject())
	{
		return;
	}

	IFileManager& FileManager = IFileManager::Get();

	FString NormalizedRoot = FPaths::ConvertRelativePathToFull(GetActiveWorkspaceRoot());
	FPaths::NormalizeDirectoryName(NormalizedRoot);

	FString AbsolutePath;
	if (!ResolveVersePath(Path, AbsolutePath))
	{
		return;
	}

	FString NormalizedAbs = AbsolutePath;
	FPaths::NormalizeDirectoryName(NormalizedAbs);
	if (NormalizedAbs.Equals(NormalizedRoot, ESearchCase::IgnoreCase))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("refusing to delete the workspace root ('%s')."), *Path));
		return;
	}

	const bool bIsDir = FileManager.DirectoryExists(*AbsolutePath);
	const bool bExists = bIsDir || FileManager.FileExists(*AbsolutePath);
	if (!bExists)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' does not exist."), *Path));
		return;
	}

	if (bIsDir)
	{
		if (UE::VerseSourceEditorSubsystem::SubtreeContainsNonVerseFile(AbsolutePath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("'%s' contains non-Verse files or links; "
					 "a directory is only deleted when its entire subtree is .verse."),
				*Path));
			return;
		}

		if (!bRecursive)
		{
			bool bAnyEntry = false;
			FileManager.IterateDirectoryStat(*AbsolutePath,
				[&bAnyEntry](const TCHAR* /*Filename*/, const FFileStatData& /*Stat*/) -> bool
				{
					bAnyEntry = true;
					return false;
				});
			if (bAnyEntry)
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("'%s' is a non-empty directory; "
						 "pass bRecursive=true to delete recursively."),
					*Path));
				return;
			}
		}
	}
	else if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(Path))
	{
		return;
	}

	// Enumerate the .verse files this item will remove BEFORE deleting, so the asset registry can be
	// notified afterward (the paths no longer exist to enumerate once deleted).
	TArray<FString> VerseFiles;
	UE::VerseSourceEditorSubsystem::CollectVerseFilesUnder(AbsolutePath, VerseFiles);

	const bool bOk = bIsDir
		? FileManager.DeleteDirectory(*AbsolutePath, /*RequireExists=*/ true, /*Tree=*/ bRecursive)
		: FileManager.Delete(*AbsolutePath, /*RequireExists=*/ true, /*EvenReadOnly=*/ false, /*Quiet=*/ true);
	if (!bOk)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("failed to delete '%s'."), *Path));
		return;
	}

	// Announce each removed .verse file so the next build drops it from the package's file set.
	for (const FString& VerseFile : VerseFiles)
	{
		UE::VerseSourceEditorSubsystem::NotifyAssetRegistryOfVerseFile(VerseFile, /*bCreated=*/ false);
	}

	return;
}

void UVerseSourceEditorSubsystem::Move(
	const FString& SourcePath,
	const FString& DestinationPath)
{
	if (!RequireActiveProject())
	{
		return;
	}

	IFileManager& FileManager = IFileManager::Get();

	FString SourceAbsolutePath;
	FString DestinationAbsolutePath;
	if (!ResolveVersePath(SourcePath, SourceAbsolutePath))
	{
		return;
	}
	if (!ResolveVersePath(DestinationPath, DestinationAbsolutePath))
	{
		return;
	}

	const bool bSourceIsDirectory  = FileManager.DirectoryExists(*SourceAbsolutePath);
	const bool bSourceExists = bSourceIsDirectory || FileManager.FileExists(*SourceAbsolutePath);
	if (!bSourceExists)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("source '%s' does not exist."), *SourcePath));
		return;
	}

	if (bSourceIsDirectory)
	{
		if (UE::VerseSourceEditorSubsystem::SubtreeContainsNonVerseFile(SourceAbsolutePath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("source '%s' contains non-Verse files or links; "
					 "a directory is only moved when its entire subtree is .verse."),
				*SourcePath));
			return;
		}
	}
	else
	{
		if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(SourcePath))
		{
			return;
		}
		if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(DestinationPath))
		{
			return;
		}
	}

	if (FileManager.DirectoryExists(*DestinationAbsolutePath) || FileManager.FileExists(*DestinationAbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("destination '%s' already exists; refusing to overwrite."), *DestinationPath));
		return;
	}

	if (UE::VerseSourceEditorSubsystem::RejectIfDestinationParentMissing(DestinationAbsolutePath, DestinationPath))
	{
		return;
	}

	if (bSourceIsDirectory && UE::VerseSourceEditorSubsystem::IsPathInsideDirectory(DestinationAbsolutePath, SourceAbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("destination '%s' is inside source '%s'; a directory cannot be moved into itself."),
			*DestinationPath, *SourcePath));
		return;
	}

	// Enumerate the source's .verse files BEFORE the move so they can be announced as removed afterward.
	TArray<FString> SourceVerseFiles;
	UE::VerseSourceEditorSubsystem::CollectVerseFilesUnder(SourceAbsolutePath, SourceVerseFiles);

	if (!FileManager.Move(*DestinationAbsolutePath, *SourceAbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("failed to move '%s' -> '%s'."), *SourcePath, *DestinationPath));
		return;
	}

	// A move is a remove at the source plus an add at the dest. Announce both so the next build moves
	// the files between packages (and flags a now-dangling reference if the dest left the module).
	for (const FString& SourceVerseFile : SourceVerseFiles)
	{
		UE::VerseSourceEditorSubsystem::NotifyAssetRegistryOfVerseFile(SourceVerseFile, /*bCreated=*/ false);
	}
	TArray<FString> DestinationVerseFiles;
	UE::VerseSourceEditorSubsystem::CollectVerseFilesUnder(DestinationAbsolutePath, DestinationVerseFiles);
	for (const FString& DestinationVerseFile : DestinationVerseFiles)
	{
		UE::VerseSourceEditorSubsystem::NotifyAssetRegistryOfVerseFile(DestinationVerseFile, /*bCreated=*/ true);
	}

	return;
}

void UVerseSourceEditorSubsystem::Copy(
	const FString& SourcePath,
	const FString& DestinationPath,
	bool bRecursive)
{
	if (!RequireActiveProject())
	{
		return;
	}

	IFileManager& FileManager = IFileManager::Get();

	FString SourceAbsolutePath;
	FString DestinationAbsolutePath;
	if (!ResolveVersePath(SourcePath, SourceAbsolutePath))
	{
		return;
	}
	if (!ResolveVersePath(DestinationPath, DestinationAbsolutePath))
	{
		return;
	}

	const bool bSourceIsDirectory  = FileManager.DirectoryExists(*SourceAbsolutePath);
	const bool bSourceExists = bSourceIsDirectory || FileManager.FileExists(*SourceAbsolutePath);
	if (!bSourceExists)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("source '%s' does not exist."), *SourcePath));
		return;
	}

	if (bSourceIsDirectory)
	{
		if (!bRecursive)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("source '%s' is a directory; pass bRecursive=true to copy its subtree."),
				*SourcePath));
			return;
		}

		if (UE::VerseSourceEditorSubsystem::SubtreeContainsNonVerseFile(SourceAbsolutePath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("source '%s' contains non-Verse files or links; "
					 "a directory is only copied when its entire subtree is .verse."),
				*SourcePath));
			return;
		}
	}
	else
	{
		if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(SourcePath))
		{
			return;
		}
		if (UE::VerseSourceEditorSubsystem::RejectIfNotVerseFile(DestinationPath))
		{
			return;
		}
	}

	if (FileManager.DirectoryExists(*DestinationAbsolutePath) || FileManager.FileExists(*DestinationAbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("destination '%s' already exists; refusing to overwrite."), *DestinationPath));
		return;
	}

	if (UE::VerseSourceEditorSubsystem::RejectIfDestinationParentMissing(DestinationAbsolutePath, DestinationPath))
	{
		return;
	}

	if (bSourceIsDirectory && UE::VerseSourceEditorSubsystem::IsPathInsideDirectory(DestinationAbsolutePath, SourceAbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("destination '%s' is inside source '%s'; the copy would recurse into its own output."),
			*DestinationPath, *SourcePath));
		return;
	}

	if (bSourceIsDirectory)
	{
		if (!FPlatformFileManager::Get().GetPlatformFile().CopyDirectoryTree(
			*DestinationAbsolutePath, *SourceAbsolutePath, /*bOverwriteAllExisting=*/ false))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("failed copying '%s' -> '%s'; partial state may remain on disk."),
				*SourcePath, *DestinationPath));
			return;
		}
	}
	else
	{
		const uint32 Result = FileManager.Copy(*DestinationAbsolutePath, *SourceAbsolutePath, /*Replace=*/ false);
		if (Result != COPY_OK || !FileManager.FileExists(*DestinationAbsolutePath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("failed copying '%s' -> '%s'."), *SourcePath, *DestinationPath));
			return;
		}
	}

	// The copied-in files are new to the dest location; announce them so the next build compiles them.
	TArray<FString> DestinationVerseFiles;
	UE::VerseSourceEditorSubsystem::CollectVerseFilesUnder(DestinationAbsolutePath, DestinationVerseFiles);
	for (const FString& DestinationVerseFile : DestinationVerseFiles)
	{
		UE::VerseSourceEditorSubsystem::NotifyAssetRegistryOfVerseFile(DestinationVerseFile, /*bCreated=*/ true);
	}

	return;
}

void UVerseSourceEditorSubsystem::CreateDirectory(const FString& Path)
{
	if (!RequireActiveProject())
	{
		return;
	}

	IFileManager& FileManager = IFileManager::Get();

	FString AbsolutePath;
	if (!ResolveVersePath(Path, AbsolutePath))
	{
		return;
	}

	if (FileManager.FileExists(*AbsolutePath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' exists and is a file."), *Path));
		return;
	}

	if (FileManager.DirectoryExists(*AbsolutePath))
	{
		return;
	}
	if (!FileManager.MakeDirectory(*AbsolutePath, /*Tree=*/ true))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("failed to create '%s'."), *Path));
		return;
	}

	return;
}

// =============================================================================
// Workspace package read access.
//
// Read tools additionally reach the read-only packages of the Verse workspace (built-in digests, or engine
// source), mounted alongside the project's Content. See ResolveReadPath. Editing tools stay
// confined to the project's own Content.
// =============================================================================
