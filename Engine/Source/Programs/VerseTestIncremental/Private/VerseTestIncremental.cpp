// Copyright Epic Games, Inc. All Rights Reserved.

// VerseTestIncremental: a persistent console host for the Verse compiler front end.

#include "CompileContext.h"
#include "CompileFileSystemImpl.h"
#include "CompileSessionImpl.h"
#include "FileQueries.h"
#include "FilterQueries.h"
#include "GlitchRecord.h"
#include "NessCtti.h"
#include "ParseQueries.h"
#include "ProjectQueries.h"

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Misc/CommandLine.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceStdOut.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/Boilerplate/ModuleBoilerplate.h"
#include "Modules/ModuleManager.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/HostServices/CoreHelpers.h" // for DefaultAssertHandler()
#include "uLang/HostServices/FileSystem.h"
#include "uLang/Parser/ParserPass.h"
#include "uLang/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "uLang/SourceProject/PackageRole.h"
#include "uLang/SourceProject/SourceFileProject.h"
#include "uLang/SourceProject/UploadedAtFNVersion.h"
#include "uLang/SourceProject/VerseVersion.h"
#include "uLang/Toolchain/CommandLine.h"
#include "uLang/Toolchain/ProgramBuildManager.h"

#include <stdio.h>

DEFINE_LOG_CATEGORY_STATIC(LogVerseTestIncremental, Display, All);

// Reflected for Ness so that they can be held in typed slots.
struct FBuildRecord
{
	bool bSucceeded = false;
	int32 NumErrors = 0;
	int32 NumWarnings = 0;
	int32 NumPackages = 0;
	int32 NumSnippets = 0;

	// Everything the build reported, in the order it was reported
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FBuildRecord, void, bSucceeded, NumErrors, NumWarnings, NumPackages, NumSnippets, Glitches);

// The build-wide inputs of a build. Per-package settings are read from the project.
struct FBuildSettings
{
	bool bTargetVerseVM = true;
	bool bUObjectLeniency = false;
	bool bQualifyIdentifiers = false;
	uint32 UploadedAtFNVersion = VerseFN::UploadedAtFNVersion::Latest;
};
NESS_REFLECT_STRUCT(, FBuildSettings, void, bTargetVerseVM, bUObjectLeniency, bQualifyIdentifiers, UploadedAtFNVersion);

// One `build` command: the result it got, and what the session did to get it. Not part of any query's output.
struct FBuildCommand
{
	FBuildRecord Record;
	FFileSystemCounters FileSystem;
	FQueryCounters Queries;
};

struct FReadRecord
{
	bool bRead = false;
	int32 NumBytes = 0;
	FIoHash ContentHash;
	FIoHash ContentIdentity;
};
NESS_REFLECT_STRUCT(, FReadRecord, void, bRead, NumBytes, ContentHash, ContentIdentity);

static bool ReadLine(FString& OutLine)
{
	TArray<ANSICHAR> Bytes;
	ANSICHAR Chunk[256];
	while (::fgets(Chunk, static_cast<int>(sizeof(Chunk)), stdin) != nullptr)
	{
		const int32 ChunkLength = FCStringAnsi::Strlen(Chunk);
		Bytes.Append(Chunk, ChunkLength);
		if (ChunkLength > 0 && Chunk[ChunkLength - 1] == '\n')
		{
			break;
		}
	}
	if (Bytes.IsEmpty())
	{
		return false;
	}

	const FUTF8ToTCHAR Converted(Bytes.GetData(), Bytes.Num());
	OutLine = FString(FStringView(Converted.Get(), Converted.Length()));
	OutLine.TrimEndInline();
	return true;
}

static FString ToFString(const uLang::CUTF8StringView& Text)
{
	const FUTF8ToTCHAR Converted(reinterpret_cast<const ANSICHAR*>(Text.Data()), Text.ByteLen());
	return FString(FStringView(Converted.Get(), Converted.Length()));
}

static uLang::CUTF8String ToUtf8String(const FString& Text)
{
	const FTCHARToUTF8 Converted(*Text);
	return uLang::CUTF8String(uLang::CUTF8StringView(reinterpret_cast<const char*>(Converted.Get()), static_cast<size_t>(Converted.Length())));
}

class FSession
{
public:
	FSession()
		: FileSystem(uLang::TSRef<FCompileFileSystem>::New(uLang::TSRef<uLang::CFileSystem>::New()))
		, CompileSession(*FileSystem)
		, BuildManager(MakeBuildManager())
	{
		check(Current == nullptr);
		Current = this;
		FindSearchDirectories();
	}

	bool Execute(const FString& CommandText)
	{
		const FString Line = CommandText.TrimStartAndEnd();
		if (Line.IsEmpty())
		{
			return true;
		}

		int32 CommandLength = 0;
		while (CommandLength < Line.Len() && !FChar::IsWhitespace(Line[CommandLength]))
		{
			++CommandLength;
		}
		const FString Command = Line.Left(CommandLength);
		const FString Arguments = Line.Mid(CommandLength).TrimStartAndEnd();

		if (Command == TEXT("exit") || Command == TEXT("quit"))
		{
			return false;
		}
		else if (Command == TEXT("help") || Command == TEXT("?"))
		{
			PrintHelp();
		}
		else if (Command == TEXT("open"))
		{
			Open(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("build"))
		{
			int32 Count = 1;
			if (!Arguments.IsEmpty())
			{
				Count = FCString::Atoi(*Arguments);
				if (Count < 1)
				{
					UE_LOGF(LogVerseTestIncremental, Display, "Usage: build [count], where count is 1 or more.");
					return true;
				}
			}
			for (int32 Iteration = 0; Iteration < Count; ++Iteration)
			{
				Build();
			}
		}
		else if (Command == TEXT("read"))
		{
			Read(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("overlay"))
		{
			Overlay(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("files"))
		{
			PrintFiles();
		}
		else if (Command == TEXT("stats"))
		{
			PrintStats();
		}
		else
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Unknown command `%ls`. Type `help` for the list of commands.", *Command);
		}
		return true;
	}

	bool Open(const FString& PathArgument)
	{
		FString Path = PathArgument;
		while (Path.EndsWith(TEXT("/")) || Path.EndsWith(TEXT("\\")))
		{
			Path.LeftChopInline(1);
		}

		if (Path.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: open <project>");
			PrintOpenHelp();
			return false;
		}

		// uLang::CSourceFileProject assumes an absolute path.
		TArray<FString> Candidates;
		const auto AddCandidatesFor = [&Candidates](const FString& FullPath)
		{
			if (FullPath.EndsWith(ProjectFileExtension))
			{
				Candidates.AddUnique(FullPath);
			}
			else
			{
				Candidates.AddUnique(FullPath + ProjectFileExtension);
				Candidates.AddUnique(FullPath / FPaths::GetCleanFilename(FullPath) + ProjectFileExtension);
			}
		};

		for (const FString& FullPath : GetSearchPaths(Path))
		{
			AddCandidatesFor(FullPath);
		}

		for (const FString& Candidate : Candidates)
		{
			if (FPaths::FileExists(Candidate))
			{
				ProjectFilePath = uLang::FilePathUtils::NormalizePath(ToUtf8String(Candidate));
				LastProject.Reset();
				FileSystem->ClearOverlay();
				UE_LOGF(LogVerseTestIncremental, Display, "Opened %s", ProjectFilePath.AsCString());
				return true;
			}
		}

		UE_LOGF(LogVerseTestIncremental, Display, "Could not find a project for `%ls`. Looked for:", *Path);
		for (const FString& Candidate : Candidates)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "  %ls", *Candidate);
		}
		PrintOpenHelp();
		return false;
	}

	void PrintOpenHelp() const
	{
		const auto DirectoryOrNotFound = [](const FString& Directory) -> const TCHAR*
		{
			return Directory.IsEmpty() ? TEXT("(not found)") : *Directory;
		};
		UE_LOGF(LogVerseTestIncremental, Display, "A relative path is looked for in, in order:");
		UE_LOGF(LogVerseTestIncremental, Display, "  1. Test projects:    %ls", DirectoryOrNotFound(TestProjectsDirectory));
		UE_LOGF(LogVerseTestIncremental, Display, "  2. Workspace root:   %ls", DirectoryOrNotFound(RootDirectory));
		UE_LOGF(LogVerseTestIncremental, Display, "  3. Launch directory: %ls", DirectoryOrNotFound(LaunchDirectory));

		if (TestProjectsDirectory.IsEmpty())
		{
			return;
		}
		UE_LOGF(LogVerseTestIncremental, Display, "Test projects:");
		IFileManager::Get().IterateDirectory(*TestProjectsDirectory, [](const TCHAR* FilenameOrDirectory, bool bIsDirectory)
		{
			if (bIsDirectory)
			{
				const FString Name = FPaths::GetCleanFilename(FilenameOrDirectory);
				if (FPaths::FileExists(FString(FilenameOrDirectory) / Name + ProjectFileExtension))
				{
					UE_LOGF(LogVerseTestIncremental, Display, "  %ls", *Name);
				}
			}
			return true; // continue iteration
		});
	}

	bool HasProject() const { return ProjectFilePath.IsFilled(); }

	bool HasFailedBuild() const
	{
		for (const FBuildCommand& Build : Builds)
		{
			if (!Build.Record.bSucceeded)
			{
				return true;
			}
		}
		return false;
	}

private:
	static constexpr const TCHAR* ProjectFileExtension = TEXT(".vproject");

	void FindSearchDirectories()
	{
		const FString CachedLaunchDirectory = FPaths::LaunchDir();
		LaunchDirectory = CachedLaunchDirectory.IsEmpty() ? FString() : FPaths::ConvertRelativePathToFull(CachedLaunchDirectory); // also normalizes the slashes
		RootDirectory = FPaths::ConvertRelativePathToFull(FPaths::RootDir());

		const FString Candidate = FPaths::ConvertRelativePathToFull(FPaths::EngineDir()) / TEXT("Source/Programs/VerseTestIncremental/TestProjects");
		if (FPaths::DirectoryExists(Candidate))
		{
			TestProjectsDirectory = Candidate;
		}
	}

	static uLang::TSRef<uLang::CProgramBuildManager> MakeBuildManager()
	{
		// Front end only: a parser and a semantic analyzer, and no assembler.
		const uLang::SBuildManagerParams Params = {
			._ToolchainOverrides{
				.Parser = uLang::TSPtr<uLang::IParserPass>(uLang::TSPtr<uLang::CParserPass>::New()),
				.SemanticAnalyzer = uLang::TSPtr<uLang::ISemanticAnalyzerPass>(uLang::TSPtr<uLang::CSemanticAnalyzerPass>::New())}};
		return uLang::TSRef<uLang::CProgramBuildManager>::New(Params);
	}

	void Build()
	{
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		UE_LOGF(LogVerseTestIncremental, Display, "Build %d", Builds.Num() + 1);

		const FQueryCounters QueriesBefore = CompileSession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		CompileSession.BeginSession();
		const TCompileHandle<FBuildRecord> Handle = CompileSession.RequestQuery(&FSession::BuildQuery, ProjectFilePath, FBuildSettings());
		CompileSession.Execute(Handle);

		FBuildCommand Build;
		Build.Record = *Handle.Get();
		Build.FileSystem = FileSystem->GetCounters() - FileSystemBefore;
		Build.Queries = CompileSession.GetQueryCounters() - QueriesBefore;
		Builds.Add(Build);

		PrintBuild(Build.Record);
		PrintFileSystemCounters(Build.FileSystem);
		PrintQueryCounters(Build.Queries);
		UE_LOGF(LogVerseTestIncremental, Display, "  Content hash %ls", *LexToString(Handle.GetContentHash()));
		UE_LOGF(LogVerseTestIncremental, Display, "  Handle identity %ls", *LexToString(Handle.Identity));
	}

	// The project path is what names a build. The host session is reached through Current, as a pointer cannot be
	// part of a query's identity.
	static void BuildQuery(ICompileContext& Context, TOutputHandle<FBuildRecord> OutHandle, uLang::CUTF8String ProjectPath, FBuildSettings Settings)
	{
		check(Current != nullptr && Current->ProjectFilePath == ProjectPath);
		FBuildRecord Record;
		Current->RunBuild(Context, Settings, Record);
		OutHandle.Finalize(MoveTemp(Record));
	}

	// 1 - initial version
	// 2 - takes FBuildSettings, and gives the toolchain Vsts from the parse and filter queries
	// 3 - reports the glitches of the parse and filter queries, and does not compile after a syntax error
	// 4 - FBuildRecord carries every glitch of the build
	// 5 - makes the source project from the project layout query
	static inline const FQueryRegistration BuildQueryRegistration{&FSession::BuildQuery, "BuildQuery", 5};

	// Gives every source snippet its Vst from the parse and filter queries, so that the toolchain does not parse it,
	// and reports the glitches of those queries to Diagnostics.
	// A snippet whose file cannot be parsed is left alone, for the toolchain to report. Digests are left alone too.
	static void SetSnippetVsts(ICompileContext& Context, const uLang::CSourceProject& Project, const FBuildSettings& Settings, uLang::CDiagnostics& Diagnostics)
	{
		const FVstFilterSettings FilterSettings{Settings.bTargetVerseVM, Settings.bUObjectLeniency, Settings.bQualifyIdentifiers};

		for (const uLang::CSourceProject::SPackage& Package : Project._Packages)
		{
			const uLang::CSourcePackage::SSettings& PackageSettings = Package._Package->GetSettings();
			if (PackageSettings._Role == uLang::ExternalPackageRole && Package._Package->_Digest.IsSet())
			{
				continue;
			}

			// As CToolchain::FillInVst works them out
			const FParseSettings ParseSettings{
				PackageSettings._VerseVersion.Get(Verse::Version::Default),
				PackageSettings.GetUploadedAtFNVersion(Settings.UploadedAtFNVersion)};
			const bool bFilter = PackageSettings._VerseScope != uLang::EVerseScope::PublicUser;

			Package._Package->_RootModule->VisitAll([&Context, &ParseSettings, &FilterSettings, &Diagnostics, bFilter](const uLang::CSourceModule& Module)
			{
				for (const uLang::TSRef<uLang::ISourceSnippet>& SourceSnippet : Module._SourceSnippets)
				{
					TCompileHandle<FParsedSnippet> Parsed = Context.Execute(ParseSnippetQuery, SourceSnippet->GetPath(), ParseSettings);
					if (bFilter)
					{
						Parsed = Context.Execute(FilterSnippetQuery, Parsed, FilterSettings);
					}

					const FParsedSnippet* Snippet = Parsed.Get();
					if (Snippet == nullptr)
					{
						continue;
					}

					for (const FGlitchRecord& Glitch : Snippet->Glitches)
					{
						Diagnostics.AppendGlitch(MakeGlitch(Glitch));
					}

					// The toolchain clones it, so the one in the handle is not changed.
					SourceSnippet->SetVst(Snippet->Vst.AsRef());
				}
				return true;
			});
		}
	}

	// The source project of the project layout query's packages, which name their files, so nothing is scanned.
	// Null if the project file could not be used.
	uLang::TSPtr<uLang::CSourceFileProject> MakeProject(ICompileContext& Context, uLang::CDiagnostics& Diagnostics)
	{
		const FProjectLayout* Layout = Context.Execute(ProjectLayoutQuery, ProjectFilePath).Get();
		for (const FGlitchRecord& Glitch : Layout->Glitches)
		{
			Diagnostics.AppendGlitch(MakeGlitch(Glitch));
		}
		if (Diagnostics.HasErrors())
		{
			return nullptr;
		}

		uLang::TArray<uLang::SPackageDesc> PackageDescs;
		TArray<bool> PackagesReadOnly;
		for (const TCompileHandle<FPackageLayout>& PackageHandle : Layout->Packages)
		{
			if (const FPackageLayout* Package = PackageHandle.Get())
			{
				PackageDescs.Add(Package->Desc);
				PackagesReadOnly.Add(Package->bReadOnly);
			}
		}

		const uLang::TSRef<uLang::CDiagnostics> ProjectDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
		const uLang::TSRef<uLang::CSourceFileProject> Project = uLang::TSRef<uLang::CSourceFileProject>::New(
			uLang::FilePathUtils::GetNameFromFileOrDir(ProjectFilePath), FileSystem, PackageDescs, ProjectDiagnostics, /*bValkyrieSource =*/false);
		for (const uLang::TSRef<uLang::SGlitch>& Glitch : ProjectDiagnostics->GetGlitches())
		{
			Diagnostics.AppendGlitch(Glitch);
		}

		for (int32 Index = 0; Index < PackagesReadOnly.Num(); ++Index)
		{
			Project->_Packages[Index]._bReadonly = PackagesReadOnly[Index];
		}
		return Project;
	}

	void RunBuild(ICompileContext& Context, const FBuildSettings& Settings, FBuildRecord& Record)
	{
		uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();

		const uLang::TSPtr<uLang::CSourceFileProject> Project = MakeProject(Context, *Diagnostics);
		if (Project)
		{
			Record.NumPackages = Project->_Packages.Num();
			Record.NumSnippets = Project->GetNumSnippets();
		}

		bool bCompiled = false;
		if (Project && !Diagnostics->HasErrors())
		{
			uLang::SBuildParams Params;
			Params._bSemanticAnalysisOnly = true;
			Params._bGenerateDigests = false;
			Params._bGenerateCode = false;
			Params._LinkType = uLang::SBuildParams::ELinkParam::Skip;
			Params._TargetVM = Settings.bTargetVerseVM ? uLang::SBuildParams::EWhichVM::VerseVM : uLang::SBuildParams::EWhichVM::BPVM;
			Params._bUObjectLeniency = Settings.bUObjectLeniency;
			Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;
			Params._UploadedAtFNVersion = Settings.UploadedAtFNVersion;

			SetSnippetVsts(Context, *Project, Settings, *Diagnostics);

			// As CToolchain::BuildProject, nothing is compiled if a snippet has a syntax error.
			if (!Diagnostics->HasErrors())
			{
				// CProgramBuildManager::Build, with the toolchain told to use the Vsts set above
				uLang::SBuildContext BuildContext(Diagnostics);
				BuildContext._Params = Params;
				BuildContext.bCloneValidSnippetVsts = true;

				BuildManager->SetSourceProject(Project.AsRef());
				BuildManager->ResetSemanticProgram();
				const uLang::SBuildResults Results = BuildManager->BuildProject(*Project, BuildContext);
				bCompiled = !Results.HasFailure();
			}
		}

		Record.NumErrors = Diagnostics->GetErrorNum();
		Record.NumWarnings = Diagnostics->GetWarningNum();
		Record.bSucceeded = bCompiled && Record.NumErrors == 0;
		for (const uLang::TSRef<uLang::SGlitch>& Glitch : Diagnostics->GetGlitches())
		{
			Record.Glitches.Add(MakeGlitchRecord(*Glitch));
		}

		LastProject = Project;
	}

	TArray<FString> GetSearchPaths(const FString& Path) const
	{
		TArray<FString> SearchPaths;
		if (FPaths::IsRelative(Path))
		{
			for (const FString* BaseDirectory : {&TestProjectsDirectory, &RootDirectory, &LaunchDirectory})
			{
				if (!BaseDirectory->IsEmpty())
				{
					SearchPaths.AddUnique(FPaths::ConvertRelativePathToFull(*BaseDirectory, Path));
				}
			}
		}
		if (SearchPaths.IsEmpty())
		{
			SearchPaths.Add(FPaths::ConvertRelativePathToFull(Path));
		}
		return SearchPaths;
	}

	void Overlay(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			FileSystem->ClearOverlay();
			UE_LOGF(LogVerseTestIncremental, Display, "No overlay");
			return;
		}
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		const TArray<FString> SearchPaths = GetSearchPaths(Path);
		const FString* FoundPath = SearchPaths.FindByPredicate([](const FString& SearchPath) { return FPaths::DirectoryExists(SearchPath); });
		if (FoundPath == nullptr)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Could not find a directory for `%ls`. Looked for:", *Path);
			for (const FString& SearchPath : SearchPaths)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %ls", *SearchPath);
			}
			return;
		}

		const uLang::CUTF8String BaseDirectory = uLang::FilePathUtils::GetDirectory(ProjectFilePath, /*bIncludeDirEndSlash =*/true);
		const uLang::CUTF8String OverlayDirectory = uLang::FilePathUtils::NormalizePath(ToUtf8String(*FoundPath / TEXT("")));
		FileSystem->SetOverlay(BaseDirectory, OverlayDirectory);
		UE_LOGF(LogVerseTestIncremental, Display, "Files under %s are read from %s when they exist there", BaseDirectory.AsCString(), OverlayDirectory.AsCString());
	}

	void Read(const FString& Path)
	{
		if (Path.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: read <path>");
			return;
		}

		// A missing file is still requested, so that the queries report it.
		const TArray<FString> SearchPaths = GetSearchPaths(Path);
		const FString* FoundPath = SearchPaths.FindByPredicate([](const FString& SearchPath) { return FPaths::FileExists(SearchPath); });
		const uLang::CUTF8String FullPath = uLang::FilePathUtils::NormalizePath(ToUtf8String(FoundPath != nullptr ? *FoundPath : SearchPaths[0]));

		const FQueryCounters QueriesBefore = CompileSession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		CompileSession.BeginSession();
		const TCompileHandle<FReadRecord> Handle = CompileSession.RequestQuery(&FSession::ReadQuery, FullPath);
		CompileSession.Execute(Handle);
		const FReadRecord* Record = Handle.Get();

		if (Record->bRead)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Read %d bytes from %s", Record->NumBytes, FullPath.AsCString());
		}
		else
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Could not read `%s`", FullPath.AsCString());
		}
		PrintFileSystemCounters(FileSystem->GetCounters() - FileSystemBefore);
		PrintQueryCounters(CompileSession.GetQueryCounters() - QueriesBefore);
		UE_LOGF(LogVerseTestIncremental, Display, "  Content hash %ls", *LexToString(Record->ContentHash));
		UE_LOGF(LogVerseTestIncremental, Display, "  File data identity %ls", *LexToString(Record->ContentIdentity));
		UE_LOGF(LogVerseTestIncremental, Display, "  Handle identity %ls", *LexToString(Handle.Identity));
	}

	static void ReadQuery(ICompileContext& Context, TOutputHandle<FReadRecord> OutHandle, uLang::CUTF8String Path)
	{
		FReadRecord Record;

		const TCompileHandleUntyped Contents = Context.ReadFile(Path);
		Record.ContentHash = Contents.GetContentHash();
		Record.ContentIdentity = Contents.Identity;
		if (!Contents.IsEmpty())
		{
			Record.bRead = true;
			Record.NumBytes = static_cast<int32>(Contents.GetBytes().GetSize());
		}

		OutHandle.Finalize(MoveTemp(Record));
	}

	// 1 - initial version
	static inline const FQueryRegistration ReadQueryRegistration{&FSession::ReadQuery, "ReadQuery", 1};

	static void PrintQueryCounters(const FQueryCounters& Counters)
	{
		UE_LOGF(LogVerseTestIncremental, Display, "  Queries: %llu run, %llu reused after checking what they opened, %llu requests reused a finished result, %llu reused one in progress",
			Counters.NumRun, Counters.NumRevalidated, Counters.NumReusedFinished, Counters.NumReusedInProgress);
	}

	static void PrintBuild(const FBuildRecord& Record)
	{
		for (const FGlitchRecord& GlitchRecord : Record.Glitches)
		{
			const uLang::TSRef<uLang::SGlitch> Glitch = MakeGlitch(GlitchRecord);
			const uLang::CUTF8String Message = Glitch->AsFormattedString();
			if (Glitch->_Result.IsError())
			{
				UE_LOGF(LogVerseTestIncremental, Error, "  %s", Message.AsCString());
			}
			else
			{
				UE_LOGF(LogVerseTestIncremental, Warning, "  %s", Message.AsCString());
			}
		}

		UE_LOGF(LogVerseTestIncremental, Display, "  %s: %d error%s, %d warning%s",
			Record.bSucceeded ? "SUCCEEDED" : "FAILED",
			Record.NumErrors, Record.NumErrors == 1 ? "" : "s",
			Record.NumWarnings, Record.NumWarnings == 1 ? "" : "s");
		UE_LOGF(LogVerseTestIncremental, Display, "  Project: %d packages, %d source files", Record.NumPackages, Record.NumSnippets);
	}

	static void PrintFileSystemCounters(const FFileSystemCounters& Counters)
	{
		UE_LOGF(LogVerseTestIncremental, Display, "  File system: %llu file reads (%llu bytes), %llu directory scans, %llu existence checks",
			Counters.NumFileReads,
			Counters.NumBytesRead,
			Counters.NumDirectoryScans,
			Counters.NumExistenceChecks);
	}

	void PrintFiles() const
	{
		if (!LastProject)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Nothing has been built yet. Use `build` first.");
			return;
		}

		for (const uLang::CSourceProject::SPackage& Package : LastProject->_Packages)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "%s  (%s, %d source files)",
				Package._Package->GetName().AsCString(),
				Package._Package->GetSettings()._VersePath.AsCString(),
				Package._Package->GetNumSnippets());
			Package._Package->_RootModule->VisitAll([](const uLang::CSourceModule& Module)
			{
				for (const uLang::TSRef<uLang::ISourceSnippet>& Snippet : Module._SourceSnippets)
				{
					UE_LOGF(LogVerseTestIncremental, Display, "  %s", Snippet->GetPath().AsCString());
				}
				return true;
			});
		}
	}

	void PrintStats() const
	{
		if (Builds.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Nothing has been built yet. Use `build` first.");
			return;
		}

		UE_LOGF(LogVerseTestIncremental, Display, "Build  Result      Files     Reads       Bytes   Queries");
		for (int32 Index = 0; Index < Builds.Num(); ++Index)
		{
			const FBuildCommand& Build = Builds[Index];
			UE_LOGF(LogVerseTestIncremental, Display, "%5d  %-9s  %6d  %8llu  %10llu  %8llu",
				Index + 1,
				Build.Record.bSucceeded ? "succeeded" : "failed",
				Build.Record.NumSnippets,
				Build.FileSystem.NumFileReads,
				Build.FileSystem.NumBytesRead,
				Build.Queries.NumRun);
		}
	}

	static void PrintHelp()
	{
		UE_LOGF(LogVerseTestIncremental, Display, "Commands:");
		UE_LOGF(LogVerseTestIncremental, Display, "  open <project> Select the project to compile: a .vproject path, or the name of a test project.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With no argument, shows where it looks and lists the test projects.");
		UE_LOGF(LogVerseTestIncremental, Display, "  build [count]  Recreate the source project from disk and compile it, count times (default 1).");
		UE_LOGF(LogVerseTestIncremental, Display, "  read <path>    Read one file through the query based compiler.");
		UE_LOGF(LogVerseTestIncremental, Display, "  overlay [dir]  Read the project's files from dir where it has one at the same relative path.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With no argument, removes the overlay.");
		UE_LOGF(LogVerseTestIncremental, Display, "  files          List the packages and source files of the last build.");
		UE_LOGF(LogVerseTestIncremental, Display, "  stats          Show one line per build so far: result and file reads.");
		UE_LOGF(LogVerseTestIncremental, Display, "  help           Show this list.");
		UE_LOGF(LogVerseTestIncremental, Display, "  exit           End the session.");
	}

	// The one host session, for BuildQuery
	static inline FSession* Current = nullptr;

	uLang::TSRef<FCompileFileSystem> FileSystem;

	// Lives as long as the host, so results survive between commands.
	FCompileSession CompileSession;

	uLang::TSRef<uLang::CProgramBuildManager> BuildManager;

	// Where a relative path is looked for, in this order. Empty if not found.
	FString TestProjectsDirectory;
	FString RootDirectory;
	FString LaunchDirectory;

	// Absolute path of the open project file.
	uLang::CUTF8String ProjectFilePath;
	uLang::TSPtr<uLang::CSourceFileProject> LastProject;
	TArray<FBuildCommand> Builds;
};

static void PrintUsage()
{
	UE_LOGF(LogVerseTestIncremental, Display, "Usage: VerseTestIncremental [project] [-run=\"command;command;...\"]");
	UE_LOGF(LogVerseTestIncremental, Display, "");
	UE_LOGF(LogVerseTestIncremental, Display, "With -run, the commands are executed in order and the program exits. Without it, commands are read from");
	UE_LOGF(LogVerseTestIncremental, Display, "standard input until `exit`.");
}

AUTORTFM_DISABLE int main(int ArgC, char* ArgV[])
{
	FPlatformMisc::CacheLaunchDir();

	FCommandLine::Set(*FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr));

	GPrintLogCategory = false;
	GPrintLogVerbosity = false;
	FOutputDeviceStdOutput StdOutput;
	GLog->AddOutputDevice(&StdOutput);

	ON_SCOPE_EXIT
	{
		GLog->RemoveOutputDevice(&StdOutput);

		if (!IsEngineExitRequested())
		{
			RequestEngineExit(TEXT("VerseTestIncremental completed"));
		}
	};

	uLang::SSystemParams SystemParams = {ULANG_API_VERSION, &malloc, &realloc, &free, &uLang::DefaultAssertHandler, &uLang::DefaultLogMessage};
	uLang::Initialize(SystemParams);

	uLang::CommandLine::Init(ArgC, ArgV);

	bool bHasRunSwitch = false;
	FString Script;
	for (const uLang::CUTF8String& Switch : uLang::CommandLine::Get()._Switches)
	{
		uLang::CUTF8StringView Value;
		if (Switch == "help" || Switch == "?")
		{
			PrintUsage();
			return 0;
		}
		if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "run", Value))
		{
			bHasRunSwitch = true;
			Script = ToFString(Value);
		}
	}

	BindRegisteredNessTypes();

	FSession Session;

	if (uLang::CommandLine::Get()._Tokens.Num() > 0)
	{
		if (!Session.Open(ToFString(uLang::CommandLine::Get()._Tokens[0])))
		{
			return 1;
		}
	}

	if (bHasRunSwitch)
	{
		// The exit code says whether every build succeeded.
		TArray<FString> Commands;
		Script.ParseIntoArray(Commands, TEXT(";"), /*InCullEmpty =*/true);
		for (const FString& Command : Commands)
		{
			const FString CommandText = Command.TrimStartAndEnd();
			if (CommandText.IsEmpty())
			{
				continue;
			}
			UE_LOGF(LogVerseTestIncremental, Display, "> %ls", *CommandText);
			if (!Session.Execute(CommandText))
			{
				break;
			}
		}
		return Session.HasFailedBuild() ? 1 : 0;
	}

	UE_LOGF(LogVerseTestIncremental, Display, "VerseTestIncremental. Type `help` for the list of commands.");
	if (!Session.HasProject())
	{
		Session.PrintOpenHelp();
	}
	FString Line;
	while (ReadLine(Line))
	{
		if (!Session.Execute(Line))
		{
			break;
		}
	}
	return 0;
}

IMPLEMENT_MODULE(FDefaultModuleImpl, VerseTestIncremental)

// Routes operator new and delete to FMemory. Ness allocates with FMemory::Malloc and frees with delete.
REPLACEMENT_OPERATOR_NEW_AND_DELETE
TCHAR GInternalProjectName[64] = TEXT("VerseTestIncremental");
IMPLEMENT_FOREIGN_ENGINE_DIR()
