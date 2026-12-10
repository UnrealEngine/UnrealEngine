// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// VerseTestIncremental: a persistent console host for the Verse compiler front end.

#include "Compiler/AccessLevelQueries.h"
#include "Compiler/BuildQueries.h"
#include "Compiler/DataDefinitionQueries.h"
#include "Compiler/DeclarationQueries.h"
#include "Compiler/DefinitionTypeQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/FilterQueries.h"
#include "Compiler/FunctionSignatureQueries.h"
#include "Compiler/GlitchQueries.h"
#include "Compiler/GlitchRecord.h"
#include "Compiler/LegacyBuild.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ParseQueries.h"
#include "Compiler/ProjectQueries.h"
#include "Compiler/TypeExpressionQueries.h"
#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/FileQueries.h"
#include "QueryEngine/QueryArguments.h"
#include "QueryEngine/QueryContext.h"
#include "QueryEngine/QueryHandle.h"
#include "QueryEngine/QueryRegistry.h"
#include "QueryEngine/QuerySessionImpl.h"
#include "QueryFileSystemImpl.h"
#include "TestScript/LegacyVerseTestScriptCmd.h"
#include "TestScript/TestScriptQueries.h"
#include "TestScript/TestScriptResult.h"

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/UnrealMemory.h"
#include "Logging/LogMacros.h"
#include "Misc/CString.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/OutputDeviceStdOut.h"
#include "Misc/Paths.h"
#include "Misc/StringBuilder.h"
#include "Misc/ScopeExit.h"
#include "Modules/Boilerplate/ModuleBoilerplate.h"
#include "Modules/ModuleManager.h"

#include "uLang/Common/Common.h"
#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/Common/Text/UTF8String.h"
#include "uLang/HostServices/CmdLineUtils.h"
#include "uLang/HostServices/CoreHelpers.h" // for DefaultAssertHandler()
#include "Compiler/Legacy/HostServices/FileSystem.h"
#include "Compiler/Legacy/Parser/ParserPass.h"
#include "Compiler/Legacy/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/SourceProject/PackageRole.h"
#include "Compiler/Legacy/SourceProject/SourceFileProject.h"
#include "Compiler/Legacy/SourceProject/SourceProject.h"
#include "Compiler/Legacy/SourceProject/VerseScope.h"
#include "Compiler/Legacy/SourceProject/VerseVersion.h"
#include "Compiler/Legacy/Toolchain/CommandLine.h"
#include "Compiler/Legacy/Toolchain/ProgramBuildManager.h"

#include <stdio.h>

DEFINE_LOG_CATEGORY_STATIC(LogVerseTestIncremental, Display, All);

// One `build` command: the result it got, and what the session did to get it. Not part of any query's output.
struct FBuildCommand
{
	FBuildRecord Record;
	FFileSystemCounters FileSystem;
	FQueryCounters Queries;
};

// Reflected for Ness so that it can be held in a typed slot.
struct FReadRecord
{
	bool bRead = false;
	int32 NumBytes = 0;
	FIoHash ContentHash;
	FIoHash ContentIdentity;
};
NESS_REFLECT_STRUCT(, FReadRecord, void, bRead, NumBytes, ContentHash, ContentIdentity);

// What `sema` prints of a type
struct FTypeText
{
	uLang::CUTF8String Text;
};
NESS_REFLECT_STRUCT(, FTypeText, void, Text);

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
	explicit FSession(const FBuildSettings& InBuildSettings)
		: FileSystem(uLang::TSRef<FQueryFileSystem>::New(uLang::TSRef<VerseLegacy::CFileSystem>::New()))
		, QuerySession(*FileSystem)
		, BuildHost{FileSystem, MakeBuildManager(), nullptr}
		, BuildSettings(InBuildSettings)
	{
		check(GCurrentBuildHost == nullptr);
		GCurrentBuildHost = &BuildHost;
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
		else if (Command == TEXT("desugar"))
		{
			Desugar();
		}
		else if (Command == TEXT("sema"))
		{
			Sema(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("semacompare"))
		{
			SemaCompare(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("legacybuild"))
		{
			BuildLegacy();
		}
		else if (Command == TEXT("legacyast"))
		{
			PrintLegacyAst(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("read"))
		{
			Read(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("overlay"))
		{
			Overlay(Arguments.TrimQuotes());
		}
		else if (Command == TEXT("test"))
		{
			if (Arguments == TEXT("-parse") || Arguments.StartsWith(TEXT("-parse ")))
			{
				Test(Arguments.Mid(6).TrimStartAndEnd().TrimQuotes(), /*bParseOnly =*/true);
			}
			else
			{
				Test(Arguments.TrimQuotes(), /*bParseOnly =*/false);
			}
		}
		else if (Command == TEXT("testcompare"))
		{
			FString ResultsPath;
			bool bSema = false;
			FString Path = Arguments;
			while (Path.StartsWith(TEXT("-sema")) || Path.StartsWith(TEXT("-results=")))
			{
				int32 OptionEnd = 0;
				while (OptionEnd < Path.Len() && !FChar::IsWhitespace(Path[OptionEnd]))
				{
					++OptionEnd;
				}
				if (Path.StartsWith(TEXT("-results=")))
				{
					ResultsPath = Path.Mid(9, OptionEnd - 9);
				}
				else
				{
					bSema = true;
				}
				Path = Path.Mid(OptionEnd).TrimStartAndEnd();
			}
			TestCompare(Path.TrimQuotes(), ResultsPath, bSema);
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

		// VerseLegacy::CSourceFileProject assumes an absolute path.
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
				BuildHost.LastProject.Reset();
				LegacyBuild.Reset();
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

	bool HasFailure() const
	{
		if (bDesugarFailed || bTestFailed || bLegacyBuildFailed)
		{
			return true;
		}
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

	static uLang::TSRef<VerseLegacy::CProgramBuildManager> MakeBuildManager()
	{
		// Front end only: a parser and a semantic analyzer, and no assembler.
		const VerseLegacy::SBuildManagerParams Params = {
			._ToolchainOverrides{
				.Parser = uLang::TSPtr<VerseLegacy::IParserPass>(uLang::TSPtr<VerseLegacy::CParserPass>::New()),
				.SemanticAnalyzer = uLang::TSPtr<VerseLegacy::ISemanticAnalyzerPass>(uLang::TSPtr<VerseLegacy::CSemanticAnalyzerPass>::New())}};
		return uLang::TSRef<VerseLegacy::CProgramBuildManager>::New(Params);
	}

	// Starts a build. Hashes every file and directory an earlier build asked the hash of,
	// so that only the hash queries of those that changed run again.
	void BeginQuerySession()
	{
		TArray<FIoHash> Changed;
		for (const FExternalQuery& Query : QuerySession.GetExternalQueries())
		{
			// Looked up here: no query is registered before the first BeginSession, and then there is none to check
			const FIoHash FileHashQueryIdentity = QuerySession.FindQueryRegistration(&FileHashQuery).BaseIdentity;
			const FIoHash DirectoryHashQueryIdentity = QuerySession.FindQueryRegistration(&DirectoryHashQuery).BaseIdentity;

			FIoHash NewHash;
			if (Query.BaseIdentity == FileHashQueryIdentity)
			{
				TQueryArguments<uLang::CUTF8String> Arguments;
				const bool bLoaded = LoadNessBlob(Query.Arguments, Arguments);
				check(bLoaded);
				NewHash = HashFile(QuerySession.GetFileSystem(), Arguments.Values.Get<0>());
			}
			else if (Query.BaseIdentity == DirectoryHashQueryIdentity)
			{
				TQueryArguments<uLang::CUTF8String, bool> Arguments;
				const bool bLoaded = LoadNessBlob(Query.Arguments, Arguments);
				check(bLoaded);
				NewHash = HashDirectory(QuerySession.GetFileSystem(), Arguments.Values.Get<0>(), Arguments.Values.Get<1>());
			}
			else
			{
				// Not one this host can check, so it runs again.
				Changed.Add(Query.Identity);
				continue;
			}

			TQueryHandle<FIoHash> Output;
			Output.Identity = Query.OutputIdentity;
			if (NewHash != *Output.Get())
			{
				Changed.Add(Query.Identity);
			}
		}

		QuerySession.BeginSession(Changed);
	}

	void Build()
	{
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		UE_LOGF(LogVerseTestIncremental, Display, "Build %d", Builds.Num() + 1);

		const FQueryCounters QueriesBefore = QuerySession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		BeginQuerySession();
		const TQueryHandle<FBuildRecord> Handle = QuerySession.RequestQuery(&BuildQuery, ProjectFilePath, BuildSettings);
		QuerySession.Execute(Handle);

		FBuildCommand Build;
		Build.Record = *Handle.Get();
		Build.FileSystem = FileSystem->GetCounters() - FileSystemBefore;
		Build.Queries = QuerySession.GetQueryCounters() - QueriesBefore;
		Builds.Add(Build);

		PrintBuild(Build.Record);
		PrintFileSystemCounters(Build.FileSystem);
		PrintQueryCounters(Build.Queries);
		UE_LOGF(LogVerseTestIncremental, Display, "  Content hash %ls", *LexToString(Handle.GetContentHash()));
		UE_LOGF(LogVerseTestIncremental, Display, "  Handle identity %ls", *LexToString(Handle.Identity));
	}

	void Desugar()
	{
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		const FQueryCounters QueriesBefore = QuerySession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		BeginQuerySession();
		const FBuildSettings& Settings = BuildSettings;
		const TQueryHandle<FBuildRecord> Handle = QuerySession.RequestQuery(&FSession::DesugarReportQuery, ProjectFilePath, Settings);
		QuerySession.Execute(Handle);

		const FBuildRecord& Record = *Handle.Get();
		bDesugarFailed |= !Record.bSucceeded;

		PrintBuild(Record);
		PrintFileSystemCounters(FileSystem->GetCounters() - FileSystemBefore);
		PrintQueryCounters(QuerySession.GetQueryCounters() - QueriesBefore);
		UE_LOGF(LogVerseTestIncremental, Display, "  Content hash %ls", *LexToString(Handle.GetContentHash()));
		UE_LOGF(LogVerseTestIncremental, Display, "  Handle identity %ls", *LexToString(Handle.Identity));

		// The same request the report query made, so nothing runs. After the counters, which it would add to.
		const FVstFilterSettings FilterSettings{Settings.bTargetVerseVM, Settings.bUObjectLeniency, Settings.bQualifyIdentifiers};
		const TQueryHandle<FDesugaredProject> ProjectHandle = QuerySession.RequestQuery(&DesugarProjectQuery, ProjectFilePath, Settings.UploadedAtFNVersion, Settings.Dialect, FilterSettings);
		QuerySession.Execute(ProjectHandle);
		PrintDesugaredProject(*ProjectHandle.Get());
	}

	// Semantic analysis through the queries, of one package: what each snippet declares, the type of each data definition
	// and what its names resolve to, and the members of each module.
	void Sema(const FString& PackageName)
	{
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		SemaFacts.Reset();
		TypedDataDefinitions.Reset();

		const FQueryCounters QueriesBefore = QuerySession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		BeginQuerySession();
		const FVstFilterSettings FilterSettings{BuildSettings.bTargetVerseVM, BuildSettings.bUObjectLeniency, BuildSettings.bQualifyIdentifiers};
		const TQueryHandle<FDesugaredProject> ProjectHandle = QuerySession.RequestQuery(&DesugarProjectQuery, ProjectFilePath, BuildSettings.UploadedAtFNVersion, BuildSettings.Dialect, FilterSettings);

		TArray<TQueryHandle<FDesugaredPackage>> Packages;
		for (const TQueryHandle<FCompilationUnit>& Unit : ProjectHandle.Get()->CompilationUnits)
		{
			for (const FCompilationUnitPackage& UnitPackage : Unit.Get()->Packages)
			{
				Packages.Add(UnitPackage.Package);
			}
		}

		const uLang::CUTF8String Name = ToUtf8String(PackageName);
		const TQueryHandle<FDesugaredPackage>* Package = Packages.FindByPredicate([&Name](const TQueryHandle<FDesugaredPackage>& Candidate) { return Name == GetPackageName(Candidate); });
		if (Package == nullptr)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: sema <package>, where package is one of:");
			for (const TQueryHandle<FDesugaredPackage>& Candidate : Packages)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %s", GetPackageName(Candidate));
			}
			return;
		}

		const uLang::CUTF8String& RootPath = Package->Get()->Settings.Get()->Settings._VersePath;
		if (Package->Get()->RootModule.IsNullOrEmpty())
		{
			PrintSnippetDeclarations(ProjectHandle, Package->Get()->Digest, QuerySession.RequestQuery(&ModulePartsQuery, ProjectHandle, RootPath));
		}
		else
		{
			PrintModuleDeclarations(ProjectHandle, RootPath, Package->Get()->RootModule);
		}
		PrintFileSystemCounters(FileSystem->GetCounters() - FileSystemBefore);
		PrintQueryCounters(QuerySession.GetQueryCounters() - QueriesBefore);
	}

	// The attributes of a built-in definition, in order, as the Legacy side of `semacompare` has them: "intrinsic, @available{4200}"
	static uLang::CUTF8String ListBuiltInAttributes(const TArray<FBuiltInAttribute>& Attributes)
	{
		uLang::CUTF8StringBuilder Text;
		for (const FBuiltInAttribute& Attribute : Attributes)
		{
			Text.Append(Text.IsFilled() ? ", " : "");
			Text.Append(Attribute.Type == VerseInc::SAttribute::EType::Attribute ? "@" : "");
			if (Attribute.Arguments.Num() == 0)
			{
				Text.Append(Attribute.Class.Get()->Name);
			}
			else
			{
				// The one archetype a built-in definition has is of `available`
				Text.AppendFormat("%s{%lld}", Attribute.Class.Get()->Name.AsCString(), static_cast<long long>(Attribute.Arguments[0].Value));
			}
		}
		return Text.MoveToString();
	}

	// The two facts of one built-in function, as the Legacy side of `semacompare` has them (ListBuiltInFacts)
	static void ListBuiltInFunctionFacts(const FBuiltInDefinition& Function, TArray<uLang::CUTF8String>& OutFacts)
	{
		const FFunctionType& FunctionType = *Function.Signature.FunctionType.Get();

		uLang::CUTF8StringBuilder Text;
		Text.Append("signature ");
		Text.Append(TypeText(Function.Signature.FunctionType));

		// AsCode leaves out the names of the parameters, the negative type of a reference and the type of a type variable
		const auto AsCodeWithReference = [](const TQueryHandle<FType>& Type)
		{
			const FReferenceType* Reference = GetNormalType(Type).Get()->As<FReferenceType>();
			return Reference == nullptr ? TypeText(Type)
				: uLang::CUTF8String("ref(%s, %s)", TypeText(Reference->NegativeValueType).AsCString(), TypeText(Reference->PositiveValueType).AsCString());
		};
		const char* Separator = "  params ";
		for (const TQueryHandle<FBuiltInDefinition>& ParamHandle : Function.Signature.Params)
		{
			const FBuiltInDefinition& Param = *ParamHandle.Get();
			Text.AppendFormat("%s%s:%s", Separator, Param.Name.AsCString(), AsCodeWithReference(Param.Type).AsCString());
			Separator = ", ";
		}
		if (GetNormalType(FunctionType.ReturnType).Get()->IsA<FReferenceType>())
		{
			Text.AppendFormat("  returns %s", AsCodeWithReference(FunctionType.ReturnType).AsCString());
		}
		Separator = "  where ";
		for (const TQueryHandle<FTypeVariableType>& VariableHandle : FunctionType.TypeVariables)
		{
			const FTypeVariableType& Variable = *VariableHandle.Get();
			Text.AppendFormat("%s%s:%s", Separator, Variable.Name.AsCString(), TypeText(Variable.PositiveType).AsCString());
			if (Variable.NegativeType != Variable.PositiveType)
			{
				Text.AppendFormat(" negative %s", TypeText(Variable.NegativeType).AsCString());
			}
			Separator = ", ";
		}
		Text.Append(FunctionType.bImplicitlySpecialized ? "  implicitly specialized" : "");

		Text.AppendFormat("  access %s", ToString(Function.DefinitionAccess));
		if (Function.Attributes.Num() > 0)
		{
			Text.AppendFormat("  attributes %s", ListBuiltInAttributes(Function.Attributes).AsCString());
		}
		if (Function.ExtensionFieldAccessorKind == EExtensionFieldAccessorKind::ExtensionMethod)
		{
			Text.Append("  extension method");
		}
		else if (Function.ExtensionFieldAccessorKind == EExtensionFieldAccessorKind::ExtensionDataMember)
		{
			Text.Append("  extension data member");
		}
		OutFacts.Add(Text.MoveToString());

		uLang::CUTF8StringBuilder Structure;
		Structure.Append("signature structure ");
		Structure.Append(DumpType(Function.Signature.FunctionType));
		for (const TQueryHandle<FBuiltInDefinition>& ParamHandle : Function.Signature.Params)
		{
			const FBuiltInDefinition& Param = *ParamHandle.Get();
			Structure.AppendFormat("  param %s:", Param.Name.AsCString());
			Structure.Append(DumpType(Param.Type));
		}
		OutFacts.Add(Structure.MoveToString());
	}

	// The package's snippets of the module at Path, then the members of the whole module, then the same for its submodules
	void PrintModuleDeclarations(const TQueryHandle<FDesugaredProject>& ProjectHandle, const uLang::CUTF8String& Path, const TQueryHandle<FDesugaredModule>& ModuleHandle)
	{
		const TQueryHandle<FModuleParts> PartsHandle = QuerySession.RequestQuery(&ModulePartsQuery, ProjectHandle, Path);
		const TQueryHandle<FModuleMembers> MembersHandle = QuerySession.RequestQuery(&ModuleMembersQuery, PartsHandle);
		UE_LOGF(LogVerseTestIncremental, Display, "  %ls  module %s, %d parts", *LexToString(MembersHandle.GetContentHash()).Left(8), Path.AsCString(), PartsHandle.Get()->Parts.Num());

		const FDesugaredModule* Module = ModuleHandle.Get();
		for (const TQueryHandle<FDesugaredSnippet>& SnippetHandle : Module->Snippets)
		{
			PrintSnippetDeclarations(ProjectHandle, SnippetHandle, PartsHandle);
		}

		// Each name through its own query, as a lookup reads it. The names are copied: a request can run queries.
		TArray<uLang::CUTF8String> Names;
		for (const FModuleMember& Member : MembersHandle.Get()->Members)
		{
			Names.Add(Member.Name);
		}

		for (const uLang::CUTF8String& Name : Names)
		{
			const TQueryHandle<FModuleMember> MemberHandle = QuerySession.RequestQuery(&ModuleMemberQuery, PartsHandle, Name);
			const FModuleMember& Member = *MemberHandle.Get();
			UE_LOGF(LogVerseTestIncremental, Display, "    %ls  name %s", *LexToString(MemberHandle.GetContentHash()).Left(8), Member.Name.AsCString());

			for (const TQueryHandle<FDeclaration>& DeclarationHandle : Member.Declarations)
			{
				const FDeclaration& Declaration = *DeclarationHandle.Get();
				UE_LOGF(LogVerseTestIncremental, Display, "      member %s  %s", GetQualifiedName(Declaration).AsCString(), ToString(Declaration.Kind));
			}
			if (Member.bSubmodule)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "      member (%s:)%s  submodule", Path.AsCString(), Member.Name.AsCString());
			}
			if (!Member.BuiltIn.IsNullOrEmpty())
			{
				const FBuiltInDefinition& BuiltIn = *Member.BuiltIn.Get();
				// As the Legacy side of `semacompare` has it: "function x3"
				const uLang::CUTF8String KindAndCount = BuiltIn.NumDefinitions > 1 ? uLang::CUTF8String("%s x%d", ToString(BuiltIn.Kind), BuiltIn.NumDefinitions) : uLang::CUTF8String(ToString(BuiltIn.Kind));
				UE_LOGF(LogVerseTestIncremental, Display, "      %ls  member %s  built-in %s", *LexToString(Member.BuiltIn.GetContentHash()).Left(8), GetQualifiedName(BuiltIn).AsCString(), KindAndCount.AsCString());
				if (!BuiltIn.AliasType.IsNullOrEmpty())
				{
					const TQueryHandle<FType> TypeHandle = BuiltIn.AliasType;
					UE_LOGF(LogVerseTestIncremental, Display, "        %ls  type %s", *LexToString(TypeHandle.GetContentHash()).Left(8), TypeText(TypeHandle).AsCString());
				}

				// The facts `semacompare` has the Legacy compiler's side of
				FSemaFact Place;
				Place.Path = BuiltIn.ModulePath;
				const uLang::CUTF8String QualifiedName = GetQualifiedName(BuiltIn);
				AddSemaFact(Place, uLang::CUTF8String("built-in %s  %s", QualifiedName.AsCString(), KindAndCount.AsCString()));
				if (!BuiltIn.AliasType.IsNullOrEmpty())
				{
					AddSemaFact(Place, uLang::CUTF8String("built-in %s  type %s", QualifiedName.AsCString(), TypeText(BuiltIn.AliasType).AsCString()));
					AddSemaFact(Place, uLang::CUTF8String("built-in %s  type structure %s", QualifiedName.AsCString(), DumpType(BuiltIn.AliasType).AsCString()));
				}

				// What else the entry has, each line as the Legacy side writes it
				TArray<uLang::CUTF8String> Details;
				if (BuiltIn.Kind != EDefinitionKind::Function)
				{
					Details.Add(uLang::CUTF8String("access %s", ToString(BuiltIn.DefinitionAccess)));
				}
				if (BuiltIn.Attributes.Num() > 0)
				{
					Details.Add(uLang::CUTF8String("attributes %s", ListBuiltInAttributes(BuiltIn.Attributes).AsCString()));
				}
				if (!BuiltIn.Type.IsNullOrEmpty())
				{
					Details.Add(uLang::CUTF8String("type %s", TypeText(BuiltIn.Type).AsCString()));
					Details.Add(uLang::CUTF8String("type structure %s  negative %s", DumpType(BuiltIn.Type).AsCString(), DumpType(BuiltIn.NegativeType).AsCString()));
				}
				if (!BuiltIn.Super.IsNullOrEmpty())
				{
					Details.Add(uLang::CUTF8String("super %s", BuiltIn.Super.Get()->Name.AsCString()));
				}
				for (const TQueryHandle<FBuiltInDefinition>& DataMemberHandle : BuiltIn.Members)
				{
					const FBuiltInDefinition& DataMember = *DataMemberHandle.Get();
					Details.Add(uLang::CUTF8String("member %s:%s%s", DataMember.Name.AsCString(), TypeText(DataMember.Type).AsCString(), DataMember.bHasDefault ? "  has default" : ""));
					Details.Add(uLang::CUTF8String("member %s  type structure %s  negative %s", DataMember.Name.AsCString(), DumpType(DataMember.Type).AsCString(), DumpType(DataMember.NegativeType).AsCString()));
				}
				for (const TQueryHandle<FBuiltInDefinition>& FunctionHandle : BuiltIn.Functions)
				{
					ListBuiltInFunctionFacts(*FunctionHandle.Get(), Details);
				}
				for (const uLang::CUTF8String& Detail : Details)
				{
					UE_LOGF(LogVerseTestIncremental, Display, "        %s", Detail.AsCString());
					AddSemaFact(Place, uLang::CUTF8String("built-in %s  %s", QualifiedName.AsCString(), Detail.AsCString()));
				}
			}
		}

		for (const TQueryHandle<FDesugaredModule>& Submodule : Module->Submodules)
		{
			PrintModuleDeclarations(ProjectHandle, uLang::CUTF8String("%s/%s", Path.AsCString(), Submodule.Get()->Name.AsCString()), Submodule);
		}
	}

	// The plain identifiers of a data definition that analysis looks up from the module: its attributes and its type
	static void GetLookedUpNames(const VerseInc::CExpressionBase& Member, TArray<uLang::CUTF8String>& OutNames)
	{
		const auto AddIdentifier = [&OutNames](const VerseInc::CExpressionBase* Expression)
		{
			if (Expression != nullptr && Expression->GetNodeType() == VerseInc::EAstNodeType::Identifier_Unresolved)
			{
				const VerseInc::CExprIdentifierUnresolved& Identifier = static_cast<const VerseInc::CExprIdentifierUnresolved&>(*Expression);
				if (!Identifier.Context() && !Identifier.Qualifier())
				{
					OutNames.AddUnique(uLang::CUTF8String(Identifier._Symbol.GetText()));
				}
			}
		};
		const auto AddAttributes = [&AddIdentifier](const VerseInc::CExpressionBase* Expression)
		{
			if (Expression != nullptr)
			{
				for (const VerseInc::SAttribute& Attribute : Expression->_Attributes)
				{
					AddIdentifier(Attribute._Expression.Get());
				}
			}
		};

		if (Member.GetNodeType() != VerseInc::EAstNodeType::Definition)
		{
			return;
		}
		const VerseInc::CExprDefinition& Definition = static_cast<const VerseInc::CExprDefinition&>(Member);

		AddAttributes(&Definition);
		const VerseInc::CExpressionBase* Element = Definition.Element().Get();
		AddAttributes(Element);
		if (Element != nullptr && Element->GetNodeType() == VerseInc::EAstNodeType::Definition_Var)
		{
			AddAttributes(static_cast<const VerseInc::CExprVar&>(*Element).Operand().Get());
		}
		AddIdentifier(Definition.ValueDomain().Get());
	}

	// A data definition `sema` printed the type of
	struct FTypedDataDefinition
	{
		FSemaFact Place;
		uLang::CUTF8String QualifiedName;
		TQueryHandle<FType> PositiveType;
		TQueryHandle<FType> NegativeType;
	};
	TArray<FTypedDataDefinition> TypedDataDefinitions;

	// For each typed data definition, the first one in fact order whose type has the same handle
	void AddTypeIdentityFacts()
	{
		TypedDataDefinitions.StableSort([](const FTypedDataDefinition& A, const FTypedDataDefinition& B)
		{
			if (A.Place.Path != B.Place.Path)
			{
				return A.Place.Path < B.Place.Path;
			}
			if (A.Place.Row != B.Place.Row)
			{
				return A.Place.Row < B.Place.Row;
			}
			return A.Place.Column < B.Place.Column;
		});

		for (const FTypedDataDefinition& Typed : TypedDataDefinitions)
		{
			const FTypedDataDefinition* FirstPositive = TypedDataDefinitions.FindByPredicate([&Typed](const FTypedDataDefinition& Other) { return Other.PositiveType == Typed.PositiveType; });
			const FTypedDataDefinition* FirstNegative = TypedDataDefinitions.FindByPredicate([&Typed](const FTypedDataDefinition& Other) { return Other.NegativeType == Typed.NegativeType; });
			AddSemaFact(Typed.Place, uLang::CUTF8String("type identity %s  negative %s", FirstPositive->QualifiedName.AsCString(), FirstNegative->QualifiedName.AsCString()));
		}
	}

	void AddSemaFact(const FSemaFact& Place, const uLang::CUTF8String& Text)
	{
		FSemaFact& Fact = SemaFacts.Add_GetRef(Place);
		Fact.Text = Text;
	}

	static bool IsFactBefore(const FSemaFact& A, const FSemaFact& B)
	{
		if (A.Path != B.Path)
		{
			return A.Path < B.Path;
		}
		if (A.Row != B.Row)
		{
			return A.Row < B.Row;
		}
		if (A.Column != B.Column)
		{
			return A.Column < B.Column;
		}
		return A.Text < B.Text;
	}

	// `sema` of one package, then each fact of its data definitions and of the built-in definitions of its modules
	// next to the Legacy compiler's of the last `legacybuild`
	void SemaCompare(const FString& PackageName)
	{
		if (!LegacyBuild.HasProgram())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Nothing has been built by the Legacy compiler yet. Use `legacybuild` first.");
			return;
		}

		TArray<FSemaFact> LegacyFacts;
		if (!LegacyBuild.ListFacts(ToUtf8String(PackageName), LegacyFacts))
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: semacompare <package>, where package is one of:");
			for (const uLang::CUTF8String& Name : LegacyBuild.GetPackageNames())
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %s", Name.AsCString());
			}
			return;
		}

		Sema(PackageName);
		AddTypeIdentityFacts();

		UE_LOGF(LogVerseTestIncremental, Display, "  Data definitions and built-in definitions, compared with the Legacy compiler:");
		if (FileSystem->HasOverlay())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "  An overlay is set, which the Legacy compiler does not see: the two sides are not of the same source.");
		}

		LegacyFacts.Sort(&IsFactBefore);
		SemaFacts.Sort(&IsFactBefore);

		const uLang::CUTF8String* Path = nullptr;
		const auto PrintFact = [&Path](const char* Side, const FSemaFact& Fact)
		{
			if (Path == nullptr || *Path != Fact.Path)
			{
				Path = &Fact.Path;
				UE_LOGF(LogVerseTestIncremental, Display, "    %s", Fact.Path.AsCString());
			}
			UE_LOGF(LogVerseTestIncremental, Display, "      %-12s  %d:%d  %s", Side, Fact.Row, Fact.Column, Fact.Text.AsCString());
		};

		int32 NumSame = 0;
		int32 NumQueriesOnly = 0;
		int32 LegacyIndex = 0;
		int32 SemaIndex = 0;
		while (LegacyIndex < LegacyFacts.Num() || SemaIndex < SemaFacts.Num())
		{
			const bool bHasLegacy = LegacyIndex < LegacyFacts.Num();
			const bool bHasQueries = SemaIndex < SemaFacts.Num();
			if (bHasLegacy && (!bHasQueries || IsFactBefore(LegacyFacts[LegacyIndex], SemaFacts[SemaIndex])))
			{
				PrintFact("legacy only", LegacyFacts[LegacyIndex]);
				++LegacyIndex;
			}
			else if (bHasQueries && (!bHasLegacy || IsFactBefore(SemaFacts[SemaIndex], LegacyFacts[LegacyIndex])))
			{
				PrintFact("queries only", SemaFacts[SemaIndex]);
				++NumQueriesOnly;
				++SemaIndex;
			}
			else
			{
				PrintFact("same", LegacyFacts[LegacyIndex]);
				++NumSame;
				++LegacyIndex;
				++SemaIndex;
			}
		}
		UE_LOGF(LogVerseTestIncremental, Display, "  %d of %d Legacy facts are the same, %d are only from the queries", NumSame, LegacyFacts.Num(), NumQueriesOnly);
	}

	// One line per candidate of the name looked up from the module, each with the content hash of the lookup
	void PrintLookup(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FModuleParts>& ModuleHandle, const uLang::CUTF8String& Name)
	{
		const TQueryHandle<FNameLookup> LookupHandle = QuerySession.RequestQuery(&LookupNameQuery, ProjectHandle, ModuleHandle, Name);
		const FString Hash = LexToString(LookupHandle.GetContentHash()).Left(8);

		const TArray<FNameCandidate> Candidates = LookupHandle.Get()->Candidates;
		if (Candidates.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  lookup %s: nothing", *Hash, Name.AsCString());
		}
		for (const FNameCandidate& Candidate : Candidates)
		{
			const FModuleMember& Member = *Candidate.Member.Get();
			for (const TQueryHandle<FDeclaration>& DeclarationHandle : Member.Declarations)
			{
				const FDeclaration& Declaration = *DeclarationHandle.Get();
				UE_LOGF(LogVerseTestIncremental, Display, "      %ls  lookup %s: %s  %s", *Hash, Name.AsCString(), GetQualifiedName(Declaration).AsCString(), ToString(Declaration.Kind));
			}
			if (Member.bSubmodule)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "      %ls  lookup %s: a submodule", *Hash, Name.AsCString());
			}
			if (!Member.BuiltIn.IsNullOrEmpty())
			{
				const FBuiltInDefinition& BuiltIn = *Member.BuiltIn.Get();
				UE_LOGF(LogVerseTestIncremental, Display, "      %ls  lookup %s: %s  built-in %s", *Hash, Name.AsCString(), GetQualifiedName(BuiltIn).AsCString(), ToString(BuiltIn.Kind));
			}
		}
	}

	// One line for the definition the name means from the module, with the content hash of the resolve
	void PrintResolved(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FModuleParts>& ModuleHandle, const uLang::CUTF8String& Name)
	{
		const TQueryHandle<FResolvedIdentifier> ResolvedHandle = QuerySession.RequestQuery(&ResolveIdentifierQuery, ProjectHandle, ModuleHandle, Name);
		const FString Hash = LexToString(ResolvedHandle.GetContentHash()).Left(8);

		// Copied: a request can run queries
		const FResolvedIdentifier Resolved = *ResolvedHandle.Get();
		if (Resolved.Kind == EResolvedKind::Declaration)
		{
			const FDeclaration& Declaration = *Resolved.Declaration.Get();
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  resolve %s: %s  %s", *Hash, Name.AsCString(), GetQualifiedName(Declaration).AsCString(), ToString(Declaration.Kind));
		}
		else if (Resolved.Kind == EResolvedKind::BuiltIn)
		{
			const FBuiltInDefinition& BuiltIn = *Resolved.BuiltIn.Get();
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  resolve %s: %s  built-in %s", *Hash, Name.AsCString(), GetQualifiedName(BuiltIn).AsCString(), ToString(BuiltIn.Kind));
		}
		else if (Resolved.Kind == EResolvedKind::Submodule)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  resolve %s: module %s", *Hash, Name.AsCString(), Resolved.Submodule.Get()->Path.AsCString());
		}
		else
		{
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  resolve %s: %s", *Hash, Name.AsCString(), ToString(Resolved.Kind));
		}
	}

	// One line for the type of a data definition, with the content hash of the query, then one for its value domain
	void PrintDataDefinitionType(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FDeclaration>& DeclarationHandle, const FSemaFact& Place)
	{
		const TQueryHandle<FDataDefinitionType> TypeHandle = QuerySession.RequestQuery(&DataDefinitionTypeQuery, ProjectHandle, DeclarationHandle);
		const FString Hash = LexToString(TypeHandle.GetContentHash()).Left(8);

		// Copied: a request can run queries
		const FDataDefinitionType Type = *TypeHandle.Get();
		const uLang::CUTF8String Text = Type.Kind != EDataDefinitionTypeKind::HasType
			? uLang::CUTF8String("type: not handled")
			: uLang::CUTF8String("type %s  negative %s", TypeText(Type.PositiveType).AsCString(), TypeText(Type.NegativeType).AsCString());
		UE_LOGF(LogVerseTestIncremental, Display, "      %ls  %s", *Hash, Text.AsCString());
		AddSemaFact(Place, Text);

		if (Type.Kind == EDataDefinitionTypeKind::HasType)
		{
			AddSemaFact(Place, uLang::CUTF8String("type structure %s  negative %s", DumpType(Type.PositiveType).AsCString(), DumpType(Type.NegativeType).AsCString()));

			FTypedDataDefinition& Typed = TypedDataDefinitions.AddDefaulted_GetRef();
			Typed.Place = Place;
			Typed.QualifiedName = GetQualifiedName(*DeclarationHandle.Get());
			Typed.PositiveType = Type.PositiveType;
			Typed.NegativeType = Type.NegativeType;
		}

		if (!Type.ValueDomain.IsNullOrEmpty())
		{
			const VerseInc::CExprDefinition& Definition = static_cast<const VerseInc::CExprDefinition&>(*DeclarationHandle.Get()->Node.Get());
			PrintTypeExpression(Type.ValueDomain, *Definition.ValueDomain().Get(), Place);
		}
	}

	// One line for the signature of a function, with the content hash of the query, then one per parameter
	void PrintFunctionSignature(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FDeclaration>& DeclarationHandle, const FSemaFact& Place)
	{
		const TQueryHandle<FFunctionSignature> SignatureHandle = QuerySession.RequestQuery(&FunctionSignatureQuery, ProjectHandle, DeclarationHandle);
		const FString Hash = LexToString(SignatureHandle.GetContentHash()).Left(8);

		// Copied: a request can run queries
		const FFunctionSignature Signature = *SignatureHandle.Get();
		if (Signature.Kind != EFunctionSignatureKind::HasSignature)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "      %ls  signature: not handled", *Hash);
			AddSemaFact(Place, "signature: not handled");
			return;
		}

		const uLang::CUTF8String Text("signature %s  negative %s", TypeText(Signature.PositiveType).AsCString(), TypeText(Signature.NegativeType).AsCString());
		UE_LOGF(LogVerseTestIncremental, Display, "      %ls  %s", *Hash, Text.AsCString());
		AddSemaFact(Place, Text);
		AddSemaFact(Place, uLang::CUTF8String("signature structure %s  negative %s", DumpType(Signature.PositiveType).AsCString(), DumpType(Signature.NegativeType).AsCString()));

		for (const FFunctionParam& Param : Signature.Params)
		{
			uLang::CUTF8StringBuilder ParamText;
			ParamText.AppendFormat("param %s  type structure %s  negative %s", Param.Name.AsCString(), DumpType(Param.PositiveType).AsCString(), DumpType(Param.NegativeType).AsCString());
			ParamText.Append(Param.bNamed ? "  named" : "");
			// As the legacy side: the default is the value of the parameter's definition
			const VerseInc::CExpressionBase* ParamNode = Param.Node.Get();
			ParamText.Append(ParamNode != nullptr && static_cast<const VerseInc::CExprDefinition&>(*ParamNode).Value() ? "  has default" : "");
			if (!Param.ImplicitParam.IsNullOrEmpty())
			{
				ParamText.AppendFormat("  type variable %s", Param.ImplicitParam.Get()->Name.AsCString());
			}
			AddSemaFact(Place, ParamText.MoveToString());
		}

		if (Signature.ExtensionFieldAccessorKind == EExtensionFieldAccessorKind::ExtensionMethod)
		{
			AddSemaFact(Place, "extension method");
		}
		if (Signature.bParametricTypeScope)
		{
			AddSemaFact(Place, "parametric type");
		}
	}

	// One line for the access level of a definition, with the content hash of the query
	void PrintDefinitionAccessLevel(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FDeclaration>& DeclarationHandle, const FSemaFact& Place)
	{
		const TQueryHandle<FDefinitionAccessLevel> AccessHandle = QuerySession.RequestQuery(&DefinitionAccessLevelQuery, ProjectHandle, DeclarationHandle);
		const FString Hash = LexToString(AccessHandle.GetContentHash()).Left(8);

		const FDefinitionAccessLevel Access = *AccessHandle.Get();
		const uLang::CUTF8String Text = Access.Kind != EDefinitionAccessLevelKind::HasLevel
			? uLang::CUTF8String("access: not handled")
			: uLang::CUTF8String("access %s%s", ToString(Access.Level), Access.bStated ? "" : "  default");
		UE_LOGF(LogVerseTestIncremental, Display, "      %ls  %s", *Hash, Text.AsCString());
		AddSemaFact(Place, Text);
	}

	// One line for the number literal a data definition is initialized with, with the content hash of the query
	void PrintDataDefinitionValue(const TQueryHandle<FDeclaration>& DeclarationHandle, const FSemaFact& Definition)
	{
		// The literal is under its `-`, if it has any
		const VerseInc::CExpressionBase* Value = static_cast<const VerseInc::CExprDefinition&>(*DeclarationHandle.Get()->Node.Get()).Value().Get();
		while (Value != nullptr && Value->GetNodeType() == VerseInc::EAstNodeType::Invoke_UnaryArithmetic)
		{
			Value = static_cast<const VerseInc::CExprUnaryArithmetic&>(*Value).Operand().Get();
		}

		// TODO: every other value
		if (Value == nullptr || Value->GetNodeType() != VerseInc::EAstNodeType::Literal_Number)
		{
			return;
		}

		FSemaFact Place;
		Place.Path = Definition.Path;
		if (const VerseLegacy::Verse::Vst::Node* VstNode = Value->GetMappedVstNode().Get())
		{
			Place.Row = VstNode->Whence().BeginRow() + 1;
			Place.Column = VstNode->Whence().BeginColumn() + 1;
		}

		const TQueryHandle<FDataDefinitionValue> ValueHandle = QuerySession.RequestQuery(&DataDefinitionValueQuery, DeclarationHandle);
		const FString Hash = LexToString(ValueHandle.GetContentHash()).Left(8);

		// Copied: a request can run queries
		const FDataDefinitionValue Result = *ValueHandle.Get();
		uLang::CUTF8String Text("number: not handled");
		if (Result.Kind == EDataDefinitionValueKind::NumberLiteral)
		{
			const uLang::CUTF8String Type = TypeText(Result.Type);
			Text = Result.bFloat
				? uLang::CUTF8String("number %.17g  type %s", Result.FloatValue, Type.AsCString())
				: uLang::CUTF8String("number %lld  type %s", static_cast<long long>(Result.IntValue), Type.AsCString());
		}
		else if (Result.Kind == EDataDefinitionValueKind::Error)
		{
			Text = "value: error";
		}
		UE_LOGF(LogVerseTestIncremental, Display, "      %ls  %d:%d  %s", *Hash, Place.Row, Place.Column, Text.AsCString());
		AddSemaFact(Place, Text);
	}

	// One line for the type an expression in type position denotes, with the content hash of the type expression
	void PrintTypeExpression(const TQueryHandle<FTypeExpression>& TypeHandle, const VerseInc::CExpressionBase& Expression, const FSemaFact& Definition)
	{
		FSemaFact Place;
		Place.Path = Definition.Path;
		if (const VerseLegacy::Verse::Vst::Node* VstNode = Expression.GetMappedVstNode().Get())
		{
			Place.Row = VstNode->Whence().BeginRow() + 1;
			Place.Column = VstNode->Whence().BeginColumn() + 1;
		}

		const FString Hash = LexToString(TypeHandle.GetContentHash()).Left(8);

		// Copied: a request can run queries
		const FTypeExpression TypeExpression = *TypeHandle.Get();
		if (TypeExpression.Kind != ETypeExpressionKind::IsType)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "        %ls  %d:%d  value domain: not handled", *Hash, Place.Row, Place.Column);
			AddSemaFact(Place, "value domain: not handled");
			return;
		}

		// The alias, as the legacy Ast has it
		uLang::CUTF8String Alias;
		if (!TypeExpression.Resolved.IsNullOrEmpty())
		{
			if (const FAliasType* AliasType = TypeExpression.PositiveType.Get()->As<FAliasType>())
			{
				Alias = uLang::CUTF8String("  alias %s", GetQualifiedName(AliasType->Definition).AsCString());
			}
		}
		const uLang::CUTF8String Text("value domain: %s  negative %s%s",
			TypeText(TypeExpression.PositiveType).AsCString(), TypeText(TypeExpression.NegativeType).AsCString(), Alias.AsCString());
		UE_LOGF(LogVerseTestIncremental, Display, "        %ls  %d:%d  %s", *Hash, Place.Row, Place.Column, Text.AsCString());
		AddSemaFact(Place, Text);
	}

	// One line per glitch of the snippet, each with the content hash of the snippet's glitches
	void PrintSnippetGlitches(const TQueryHandle<FDesugaredSnippet>& SnippetHandle, const TQueryHandle<FModuleParts>& ModuleHandle)
	{
		const TQueryHandle<FSnippetGlitches> GlitchesHandle = QuerySession.RequestQuery(&SnippetGlitchesQuery, SnippetHandle, TLazyQueryHandle<FModuleParts>(ModuleHandle));
		const FString Hash = LexToString(GlitchesHandle.GetContentHash()).Left(8);
		for (const FGlitchRecord& Glitch : GlitchesHandle.Get()->Glitches)
		{
			const FSemaFact Fact = MakeGlitchFact(Glitch);
			UE_LOGF(LogVerseTestIncremental, Display, "    %ls  %d:%d  %s", *Hash, Fact.Row, Fact.Column, Fact.Text.AsCString());
			SemaFacts.Add(Fact);
		}
	}

	// One line for the snippet, then one per top-level member: where it is, what it declares, and its name.
	// Under a data definition, its type and the type its value domain denotes, its access level, the number it is initialized with, then what each name of its attributes and type is found to be from the module.
	// Then the snippet's glitches.
	// Each line starts with the content hash of what it shows, to see what an edit changes.
	void PrintSnippetDeclarations(const TQueryHandle<FDesugaredProject>& ProjectHandle, const TQueryHandle<FDesugaredSnippet>& SnippetHandle, const TQueryHandle<FModuleParts>& ModuleHandle)
	{
		const uLang::CUTF8String SnippetPath = SnippetHandle.Get()->Path;
		if (!SnippetHandle.Get()->bDesugared)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "  A snippet with errors, which has no Ast");
			PrintSnippetGlitches(SnippetHandle, ModuleHandle);
			return;
		}

		const TQueryHandle<FSnippetDeclarations> DeclarationsHandle = QuerySession.RequestQuery(&SnippetDeclarationsQuery, SnippetHandle, TLazyQueryHandle<FModuleParts>(ModuleHandle));
		UE_LOGF(LogVerseTestIncremental, Display, "  %ls  %s", *LexToString(DeclarationsHandle.GetContentHash()).Left(8), SnippetPath.AsCString());

		for (const TQueryHandle<FDeclaration>& DeclarationHandle : DeclarationsHandle.Get()->Declarations)
		{
			const FDeclaration& Declaration = *DeclarationHandle.Get();

			int32 Row = 0;
			int32 Column = 0;
			if (const VerseLegacy::Verse::Vst::Node* VstNode = Declaration.Node.Get()->GetMappedVstNode().Get())
			{
				Row = VstNode->Whence().BeginRow() + 1;
				Column = VstNode->Whence().BeginColumn() + 1;
			}
			UE_LOGF(LogVerseTestIncremental, Display, "    %ls  %d:%d  %s%s%s  %s", *LexToString(DeclarationHandle.GetContentHash()).Left(8), Row, Column,
				Declaration.bVar ? "var " : "", Declaration.bLive ? "live " : "", ToString(Declaration.Kind), Declaration.Name.AsCString());

			if (Declaration.Kind == EDeclarationKind::Data)
			{
				// Copied: a request can run queries
				TArray<uLang::CUTF8String> Names;
				GetLookedUpNames(*Declaration.Node.Get(), Names);

				// The facts `semacompare` has the Legacy compiler's side of
				FSemaFact Place;
				Place.Path = SnippetPath;
				Place.Row = Row;
				Place.Column = Column;
				AddSemaFact(Place, uLang::CUTF8String("%s%s%s  %s", Declaration.bVar ? "var " : "", Declaration.bLive ? "live " : "", ToString(Declaration.Kind), Declaration.Name.AsCString()));
				AddSemaFact(Place, uLang::CUTF8String("qualified %s", GetQualifiedName(Declaration).AsCString()));

				PrintDataDefinitionType(ProjectHandle, DeclarationHandle, Place);
				PrintDefinitionAccessLevel(ProjectHandle, DeclarationHandle, Place);
				PrintDataDefinitionValue(DeclarationHandle, Place);
				for (const uLang::CUTF8String& Name : Names)
				{
					PrintLookup(ProjectHandle, ModuleHandle, Name);
					PrintResolved(ProjectHandle, ModuleHandle, Name);
				}
			}
			else if (Declaration.Kind == EDeclarationKind::Function)
			{
				FSemaFact Place;
				Place.Path = SnippetPath;
				Place.Row = Row;
				Place.Column = Column;
				AddSemaFact(Place, uLang::CUTF8String("function  %s", Declaration.Name.AsCString()));
				AddSemaFact(Place, uLang::CUTF8String("qualified %s", GetQualifiedName(Declaration).AsCString()));

				PrintFunctionSignature(ProjectHandle, DeclarationHandle, Place);
			}
		}

		PrintSnippetGlitches(SnippetHandle, ModuleHandle);
	}

	static const char* GetPackageName(const TQueryHandle<FDesugaredPackage>& PackageHandle)
	{
		return PackageHandle.Get()->Settings.Get()->Name.AsCString();
	}

	static void CountModule(const TQueryHandle<FDesugaredModule>& ModuleHandle, int32& NumModules, int32& NumSnippets)
	{
		const FDesugaredModule* Module = ModuleHandle.Get();
		++NumModules;
		NumSnippets += Module->Snippets.Num();
		for (const TQueryHandle<FDesugaredModule>& Submodule : Module->Submodules)
		{
			CountModule(Submodule, NumModules, NumSnippets);
		}
	}

	// One line per module under the handle, indented by its depth
	static void PrintModule(const TQueryHandle<FDesugaredModule>& ModuleHandle, int32 Depth)
	{
		const FDesugaredModule* Module = ModuleHandle.Get();

		int32 NumAsts = 0;
		for (const TQueryHandle<FDesugaredSnippet>& SnippetHandle : Module->Snippets)
		{
			NumAsts += SnippetHandle.Get()->bDesugared ? 1 : 0;
		}

		TAnsiStringBuilder<256> Line;
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Line << "  ";
		}
		Line << (Module->Name.IsEmpty() ? "<root>" : Module->Name.AsCString());
		if (Module->bLegacyPublic)
		{
			Line << " (has a .vmodule file)";
		}
		UE_LOGF(LogVerseTestIncremental, Display, "        %s: %d source files, %d desugared, %d submodules", Line.ToString(), Module->Snippets.Num(), NumAsts, Module->Submodules.Num());

		for (const TQueryHandle<FDesugaredModule>& Submodule : Module->Submodules)
		{
			PrintModule(Submodule, Depth + 1);
		}
	}

	// The compilation units in order, the packages of each with what they depend on, and the modules of each package
	static void PrintDesugaredProject(const FDesugaredProject& Project)
	{
		UE_LOGF(LogVerseTestIncremental, Display, "  Project `%s`: %d compilation units", Project.Name.AsCString(), Project.CompilationUnits.Num());

		for (int32 UnitIndex = 0; UnitIndex < Project.CompilationUnits.Num(); ++UnitIndex)
		{
			const FCompilationUnit* Unit = Project.CompilationUnits[UnitIndex].Get();
			UE_LOGF(LogVerseTestIncremental, Display, "    Unit %d: %d packages", UnitIndex + 1, Unit->Packages.Num());

			for (const FCompilationUnitPackage& UnitPackage : Unit->Packages)
			{
				TAnsiStringBuilder<512> Dependencies;
				for (const TQueryHandle<FDesugaredPackage>& Dependency : UnitPackage.Dependencies)
				{
					Dependencies << (Dependencies.Len() > 0 ? ", " : "") << GetPackageName(Dependency);
				}

				const FDesugaredPackage* Package = UnitPackage.Package.Get();
				UE_LOGF(LogVerseTestIncremental, Display, "      %s: dialect %s, Verse version %u, uploaded at %u", GetPackageName(UnitPackage.Package),
					VerseLegacy::ToString(Package->Dialect.Get()->Dialect), Package->EffectiveVerseVersion, Package->UploadedAtFNVersion);
				UE_LOGF(LogVerseTestIncremental, Display, "        depends on: %s", Dependencies.Len() > 0 ? Dependencies.ToString() : "nothing");

				if (!Package->Digest.IsNullOrEmpty())
				{
					UE_LOGF(LogVerseTestIncremental, Display, "        compiled from its digest");
				}
				else
				{
					int32 NumModules = 0;
					int32 NumSnippets = 0;
					CountModule(Package->RootModule, NumModules, NumSnippets);
					UE_LOGF(LogVerseTestIncremental, Display, "        %d modules, %d source files", NumModules, NumSnippets);
					PrintModule(Package->RootModule, 0);
				}
			}
		}
	}

	// Reports the glitches of the snippet, and counts it.
	static void ReportSnippet(const TQueryHandle<FDesugaredSnippet>& SnippetHandle, VerseLegacy::CDiagnostics& Diagnostics, int32& NumSnippets)
	{
		++NumSnippets;
		for (const FGlitchRecord& Glitch : SnippetHandle.Get()->Glitches)
		{
			Diagnostics.AppendGlitch(MakeGlitch(Glitch));
		}
	}

	// Reports the glitches of the snippets in the module and its submodules, and counts the snippets.
	static void ReportModule(const TQueryHandle<FDesugaredModule>& ModuleHandle, VerseLegacy::CDiagnostics& Diagnostics, int32& NumSnippets)
	{
		if (ModuleHandle.IsNullOrEmpty())
		{
			return;
		}
		const FDesugaredModule* Module = ModuleHandle.Get();
		for (const TQueryHandle<FDesugaredSnippet>& SnippetHandle : Module->Snippets)
		{
			ReportSnippet(SnippetHandle, Diagnostics, NumSnippets);
		}

		for (const TQueryHandle<FDesugaredModule>& SubmoduleHandle : Module->Submodules)
		{
			ReportModule(SubmoduleHandle, Diagnostics, NumSnippets);
		}
	}

	// Desugars the open project through DesugarProjectQuery, and reports the glitches.
	// For the `desugar` command, until the build uses the desugar queries.
	static void DesugarReportQuery(IQueryContext& Context, TOutputHandle<FBuildRecord> OutHandle, uLang::CUTF8String ProjectPath, FBuildSettings Settings)
	{
		FBuildRecord Record;
		const uLang::TSRef<VerseLegacy::CDiagnostics> Diagnostics = uLang::TSRef<VerseLegacy::CDiagnostics>::New();

		const FVstFilterSettings FilterSettings{Settings.bTargetVerseVM, Settings.bUObjectLeniency, Settings.bQualifyIdentifiers};
		const FDesugaredProject* Project = Context.Execute(DesugarProjectQuery, ProjectPath, Settings.UploadedAtFNVersion, Settings.Dialect, FilterSettings).Get();
		for (const FGlitchRecord& Glitch : Project->Glitches)
		{
			Diagnostics->AppendGlitch(MakeGlitch(Glitch));
		}

		for (const TQueryHandle<FCompilationUnit>& UnitHandle : Project->CompilationUnits)
		{
			for (const FCompilationUnitPackage& Package : UnitHandle.Get()->Packages)
			{
				const FDesugaredPackage* Desugared = Package.Package.Get();
				++Record.NumPackages;

				for (const FGlitchRecord& Glitch : Desugared->Glitches)
				{
					Diagnostics->AppendGlitch(MakeGlitch(Glitch));
				}

				if (!Desugared->Digest.IsNullOrEmpty())
				{
					ReportSnippet(Desugared->Digest, *Diagnostics, Record.NumSnippets);
				}
				ReportModule(Desugared->RootModule, *Diagnostics, Record.NumSnippets);
			}
		}

		Record.NumErrors = Diagnostics->GetErrorNum();
		Record.NumWarnings = Diagnostics->GetWarningNum();
		Record.bSucceeded = Record.NumErrors == 0;
		for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : Diagnostics->GetGlitches())
		{
			Record.Glitches.Add(MakeGlitchRecord(*Glitch));
		}

		OutHandle.Finalize(MoveTemp(Record));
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

	// The .versetest file or directory a test command names. False, after saying why, if the command cannot run.
	bool FindTests(const FString& Path, const TCHAR* Usage, uLang::CUTF8String& OutPath)
	{
		if (Path.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: %ls", Usage);
			return false;
		}
		if (!HasProject())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Open the one the tests compile against, such as `open VerseTestScript`.");
			return false;
		}

		const TArray<FString> SearchPaths = GetSearchPaths(Path);
		const FString* FoundPath = SearchPaths.FindByPredicate([](const FString& SearchPath) { return FPaths::FileExists(SearchPath) || FPaths::DirectoryExists(SearchPath); });
		if (FoundPath == nullptr)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Could not find `%ls`. Looked for:", *Path);
			for (const FString& SearchPath : SearchPaths)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %ls", *SearchPath);
			}
			return false;
		}

		OutPath = uLang::FilePathUtils::NormalizePath(ToUtf8String(*FoundPath));
		return true;
	}

	// Runs .versetest files with the Legacy test runner, against the packages of the open project.
	void Test(const FString& Path, bool bParseOnly)
	{
		uLang::CUTF8String FullPath;
		if (FindTests(Path, TEXT("test [-parse] <file or directory>"), FullPath))
		{
			bTestFailed |= !VerseLegacy::RunTestScripts(ProjectFilePath, FullPath, /*bVerbose =*/false, bParseOnly, nullptr);
		}
	}

	static FString DescribeGlitches(const TArray<FGlitchRecord>& Glitches)
	{
		FString Text;
		for (const FGlitchRecord& Glitch : Glitches)
		{
			const uint16 Code = VerseLegacy::GetDiagnosticInfo(static_cast<VerseLegacy::EDiagnostic>(Glitch.Id)).ReferenceCode;
			Text += FString::Printf(TEXT(" %u at (%u,%u, %u,%u) \"%s\""), Code, Glitch.BeginRow + 1, Glitch.BeginColumn + 1, Glitch.EndRow + 1, Glitch.EndColumn + 1, *ToFString(Glitch.Message));
		}
		return Glitches.IsEmpty() ? FString(TEXT(" none")) : Text;
	}

	static bool IsSameGlitch(const FGlitchRecord& A, const FGlitchRecord& B)
	{
		return A.Id == B.Id && A.Message == B.Message && A.SnippetPath == B.SnippetPath
			&& A.BeginRow == B.BeginRow && A.BeginColumn == B.BeginColumn
			&& A.EndRow == B.EndRow && A.EndColumn == B.EndColumn;
	}

	// If bAnyOrder, each glitch of A is matched with one of B wherever it is.
	static bool SameGlitches(const TArray<FGlitchRecord>& A, const TArray<FGlitchRecord>& B, bool bAnyOrder = false)
	{
		if (A.Num() != B.Num())
		{
			return false;
		}
		if (!bAnyOrder)
		{
			for (int32 Index = 0; Index < A.Num(); ++Index)
			{
				if (!IsSameGlitch(A[Index], B[Index]))
				{
					return false;
				}
			}
			return true;
		}

		TArray<const FGlitchRecord*> Unmatched;
		for (const FGlitchRecord& Glitch : B)
		{
			Unmatched.Add(&Glitch);
		}
		for (const FGlitchRecord& Glitch : A)
		{
			const int32 Index = Unmatched.IndexOfByPredicate([&Glitch](const FGlitchRecord* Other) { return IsSameGlitch(Glitch, *Other); });
			if (Index == INDEX_NONE)
			{
				return false;
			}
			Unmatched.RemoveAtSwap(Index);
		}
		return true;
	}

	static bool IsParserAssert(const uLang::CUTF8String& Macro)
	{
		return Macro == "assert_valid_syntax" || Macro == "assert_syntax_error" || Macro == "assert_roundtrip";
	}

	// The assert_semantic_error asserts of a run
	struct FSemanticAssertCounts
	{
		// Run by the Legacy runner
		int32 NumLegacy = 0;

		// Of those, run by the queries
		int32 NumRun = 0;

		// Of those, passed by the queries with the glitches Legacy has, in any order
		int32 NumPassed = 0;
	};

	static void PrintAssertSide(const TCHAR* Side, const FTestAssertResult* Assert)
	{
		if (Assert == nullptr)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "    %ls not run", Side);
			return;
		}
		UE_LOGF(LogVerseTestIncremental, Display, "    %ls %ls, glitches:%ls", Side, Assert->bPassed ? TEXT("passed") : TEXT("failed"), *DescribeGlitches(Assert->Glitches));
		if (!Assert->Printed.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "      printed `%s`", Assert->Printed.AsCString());
		}
	}

	// One line of a results file: an assert, whether each side ran it and passed, and whether the two agree.
	static void AppendAssertResult(FString* OutResults, const FTestAssertResult& Assert, const FTestAssertResult* LegacyAssert, const FTestAssertResult* QueryAssert, bool bSame)
	{
		if (OutResults == nullptr)
		{
			return;
		}
		const auto Describe = [](const FTestAssertResult* Side) { return Side == nullptr ? TEXT("-") : Side->bPassed ? TEXT("1") : TEXT("0"); };
		*OutResults += FString::Printf(TEXT("A\t%s\t%u\t%u\t%s\t%s\t%d\n"), *ToFString(Assert.Macro), Assert.Row + 1, Assert.Column + 1, Describe(LegacyAssert), Describe(QueryAssert), bSame ? 1 : 0);
	}

	// Prints where the two runs of one script differ in what the parser decides, and returns how many places that is.
	// OutResults, if given, gets a line for the script and one for each assert.
	// OutSemantic is given if Legacy ran the script through semantic analysis. It counts the assert_semantic_error asserts,
	// which are not differences. One the two sides differ on is printed if bPrintSemantic. The script's own glitches are
	// not compared: Legacy's are those of the whole build.
	static int32 CompareScript(const FTestScriptResult& Legacy, const FTestScriptResult& Queries, FString* OutResults, FSemanticAssertCounts* OutSemantic, bool bPrintSemantic)
	{
		int32 NumMismatches = 0;

		if (OutResults != nullptr)
		{
			*OutResults += FString::Printf(TEXT("F\t%s\n"), *ToFString(Legacy.Path));
		}

		if (OutSemantic == nullptr && !SameGlitches(Legacy.Glitches, Queries.Glitches))
		{
			++NumMismatches;
			UE_LOGF(LogVerseTestIncremental, Error, "  %s: the script's own glitches differ", Legacy.Path.AsCString());
			UE_LOGF(LogVerseTestIncremental, Display, "    Legacy: %ls", *DescribeGlitches(Legacy.Glitches));
			UE_LOGF(LogVerseTestIncremental, Display, "    Queries:%ls", *DescribeGlitches(Queries.Glitches));
		}

		const auto IsSameAssert = [](const FTestAssertResult& A, const FTestAssertResult& B)
		{
			return A.Row == B.Row && A.Column == B.Column && A.Macro == B.Macro;
		};
		const auto PrintMismatch = [&Legacy, &NumMismatches](const FTestAssertResult& Assert, const FTestAssertResult* LegacyAssert, const FTestAssertResult* QueryAssert)
		{
			++NumMismatches;
			UE_LOGF(LogVerseTestIncremental, Error, "  %s(%u,%u): %s differs", Legacy.Path.AsCString(), Assert.Row + 1, Assert.Column + 1, Assert.Macro.AsCString());
			PrintAssertSide(TEXT("Legacy: "), LegacyAssert);
			PrintAssertSide(TEXT("Queries:"), QueryAssert);
		};

		for (const FTestAssertResult& LegacyAssert : Legacy.Asserts)
		{
			const FTestAssertResult* QueryAssert = Queries.Asserts.FindByPredicate([&](const FTestAssertResult& Other) { return IsSameAssert(LegacyAssert, Other); });
			const bool bParser = IsParserAssert(LegacyAssert.Macro);
			const bool bSame = QueryAssert != nullptr
				&& LegacyAssert.bPassed == QueryAssert->bPassed
				&& LegacyAssert.Printed == QueryAssert->Printed
				&& SameGlitches(LegacyAssert.Glitches, QueryAssert->Glitches, /*bAnyOrder =*/!bParser);
			if (bParser)
			{
				if (!bSame)
				{
					PrintMismatch(LegacyAssert, &LegacyAssert, QueryAssert);
				}
			}
			else if (OutSemantic != nullptr && LegacyAssert.Macro == "assert_semantic_error")
			{
				++OutSemantic->NumLegacy;
				OutSemantic->NumRun += QueryAssert != nullptr ? 1 : 0;
				OutSemantic->NumPassed += bSame && QueryAssert->bPassed ? 1 : 0;
				if (bPrintSemantic && !(bSame && QueryAssert->bPassed))
				{
					UE_LOGF(LogVerseTestIncremental, Display, "  %s(%u,%u): %s", Legacy.Path.AsCString(), LegacyAssert.Row + 1, LegacyAssert.Column + 1, LegacyAssert.Macro.AsCString());
					PrintAssertSide(TEXT("Legacy: "), &LegacyAssert);
					PrintAssertSide(TEXT("Queries:"), QueryAssert);
				}
			}
			AppendAssertResult(OutResults, LegacyAssert, &LegacyAssert, QueryAssert, bSame);
		}
		for (const FTestAssertResult& QueryAssert : Queries.Asserts)
		{
			if (!Legacy.Asserts.ContainsByPredicate([&](const FTestAssertResult& Other) { return IsSameAssert(QueryAssert, Other); }))
			{
				PrintMismatch(QueryAssert, nullptr, &QueryAssert);
				AppendAssertResult(OutResults, QueryAssert, nullptr, &QueryAssert, /*bSame =*/false);
			}
		}
		return NumMismatches;
	}

	// Runs .versetest files with the Legacy test runner and through the queries, and reports each assert the parser
	// decides that the two do not agree on. If ResultsPath is not empty, what every assert did is written there.
	// If bSema, both also run semantic analysis, and the assert_semantic_error asserts are counted for each script.
	// For a single script each one that does not pass is printed.
	void TestCompare(const FString& Path, const FString& ResultsPath, bool bSema)
	{
		uLang::CUTF8String FullPath;
		if (!FindTests(Path, TEXT("testcompare [-sema] [-results=<file>] <file or directory>"), FullPath))
		{
			return;
		}

		TArray<FTestScriptResult> LegacyResults;
		bTestFailed |= !VerseLegacy::RunTestScripts(ProjectFilePath, FullPath, /*bVerbose =*/false, /*bParseOnly =*/!bSema, &LegacyResults);

		const FQueryCounters QueriesBefore = QuerySession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		BeginQuerySession();

		// The packages the asserts are analyzed against
		TLazyQueryHandle<FDesugaredProject> Environment;
		if (bSema)
		{
			const FVstFilterSettings FilterSettings{BuildSettings.bTargetVerseVM, BuildSettings.bUObjectLeniency, BuildSettings.bQualifyIdentifiers};
			Environment = QuerySession.RequestQuery(&DesugarProjectQuery, ProjectFilePath, BuildSettings.UploadedAtFNVersion, BuildSettings.Dialect, FilterSettings);
		}

		int32 NumAsserts = 0;
		int32 NumFailed = 0;
		int32 NumMismatches = 0;
		FSemanticAssertCounts Semantic;
		FString Results;
		for (const FTestScriptResult& Legacy : LegacyResults)
		{
			const TQueryHandle<FTestScriptResult> Handle = QuerySession.RequestQuery(&TestScriptQuery, Legacy.Path, Environment);
			QuerySession.Execute(Handle);
			const FTestScriptResult* Queries = Handle.Get();

			for (const FTestAssertResult& Assert : Queries->Asserts)
			{
				if (IsParserAssert(Assert.Macro))
				{
					++NumAsserts;
					NumFailed += Assert.bPassed ? 0 : 1;
				}
			}

			FSemanticAssertCounts ScriptSemantic;
			NumMismatches += CompareScript(Legacy, *Queries, ResultsPath.IsEmpty() ? nullptr : &Results, bSema ? &ScriptSemantic : nullptr, /*bPrintSemantic =*/LegacyResults.Num() == 1);
			if (ScriptSemantic.NumLegacy != 0)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %s: %d of %d assert_semantic_error pass, %d not run by the queries",
					Legacy.Path.AsCString(), ScriptSemantic.NumPassed, ScriptSemantic.NumLegacy, ScriptSemantic.NumLegacy - ScriptSemantic.NumRun);
			}
			Semantic.NumLegacy += ScriptSemantic.NumLegacy;
			Semantic.NumRun += ScriptSemantic.NumRun;
			Semantic.NumPassed += ScriptSemantic.NumPassed;
		}

		if (!ResultsPath.IsEmpty())
		{
			if (FFileHelper::SaveStringToFile(Results, *ResultsPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				UE_LOGF(LogVerseTestIncremental, Display, "Results written to %ls", *ResultsPath);
			}
			else
			{
				UE_LOGF(LogVerseTestIncremental, Error, "Could not write the results to %ls", *ResultsPath);
				bTestFailed = true;
			}
		}

		UE_LOGF(LogVerseTestIncremental, Display, "Queries: %d asserts from %d files, %d failed.", NumAsserts, LegacyResults.Num(), NumFailed);
		PrintFileSystemCounters(FileSystem->GetCounters() - FileSystemBefore);
		PrintQueryCounters(QuerySession.GetQueryCounters() - QueriesBefore);
		UE_LOGF(LogVerseTestIncremental, Display, "%d differences between Legacy and the queries.", NumMismatches);
		if (bSema)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "assert_semantic_error: %d of %d pass through the queries with the glitches Legacy has, %d not run by the queries.",
				Semantic.NumPassed, Semantic.NumLegacy, Semantic.NumLegacy - Semantic.NumRun);
		}
		bTestFailed |= NumMismatches != 0 || NumFailed != 0 || Semantic.NumPassed != Semantic.NumLegacy;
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

		const FQueryCounters QueriesBefore = QuerySession.GetQueryCounters();
		const FFileSystemCounters FileSystemBefore = FileSystem->GetCounters();
		BeginQuerySession();
		const TQueryHandle<FReadRecord> Handle = QuerySession.RequestQuery(&FSession::ReadQuery, FullPath);
		QuerySession.Execute(Handle);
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
		PrintQueryCounters(QuerySession.GetQueryCounters() - QueriesBefore);
		UE_LOGF(LogVerseTestIncremental, Display, "  Content hash %ls", *LexToString(Record->ContentHash));
		UE_LOGF(LogVerseTestIncremental, Display, "  File data identity %ls", *LexToString(Record->ContentIdentity));
		UE_LOGF(LogVerseTestIncremental, Display, "  Handle identity %ls", *LexToString(Handle.Identity));
	}

	// AsCode of Type, which may make the types it asks about
	static void TypeTextQuery(IQueryContext& Context, TOutputHandle<FTypeText> OutHandle, TQueryHandle<FType> Type)
	{
		OutHandle.Finalize(FTypeText{AsCode(Context, *Type.Get())});
	}

	static uLang::CUTF8String TypeText(const TQueryHandle<FType>& Type)
	{
		return GCurrentQuerySession->RequestQuery(&FSession::TypeTextQuery, Type).Get()->Text;
	}

	static void ReadQuery(IQueryContext& Context, TOutputHandle<FReadRecord> OutHandle, uLang::CUTF8String Path)
	{
		FReadRecord Record;

		const TQueryHandleUntyped Contents = Context.ReadFile(Path);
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
	// 2 - desugars through DesugarModuleQuery, on the layout queries instead of the legacy source project
	// 3 - reads a package's settings from their own handle
	// 4 - desugars through DesugarPackageQuery, which desugars a digest too
	// 5 - was DesugarProjectQuery. Desugars through the query that now has that name.
	// 6 - passes the build's dialect on
	static constexpr uint32 DesugarReportQueryVersion = 6;

	// 1 - initial version
	static constexpr uint32 ReadQueryVersion = 1;

	// 1 - initial version
	static constexpr uint32 TypeTextQueryVersion = 1;

	static void RegisterQueries(IQuerySession& Session)
	{
		Session.RegisterQuery(&FSession::DesugarReportQuery, "DesugarReportQuery")
			.AddVersion(DesugarReportQueryVersion);

		Session.RegisterQuery(&FSession::ReadQuery, "ReadQuery")
			.AddVersion(ReadQueryVersion);

		Session.RegisterQuery(&FSession::TypeTextQuery, "TypeTextQuery")
			.AddVersion(TypeTextQueryVersion);
	}
	static inline const FQueryRegistrar QueryRegistrar{&FSession::RegisterQueries};

	static void PrintQueryCounters(const FQueryCounters& Counters)
	{
		UE_LOGF(LogVerseTestIncremental, Display, "  Queries: %llu run, %llu reused after checking what they opened, %llu requests reused a finished result, %llu reused one in progress",
			Counters.NumRun, Counters.NumRevalidated, Counters.NumReusedFinished, Counters.NumReusedInProgress);
	}

	static void PrintBuild(const FBuildRecord& Record)
	{
		for (const FGlitchRecord& GlitchRecord : Record.Glitches)
		{
			const uLang::TSRef<VerseLegacy::SGlitch> Glitch = MakeGlitch(GlitchRecord);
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
		if (!BuildHost.LastProject)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Nothing has been built yet. Use `build` first.");
			return;
		}

		for (const VerseLegacy::CSourceProject::SPackage& Package : BuildHost.LastProject->_Packages)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "%s  (%s, %d source files)",
				Package._Package->GetName().AsCString(),
				Package._Package->GetSettings()._VersePath.AsCString(),
				Package._Package->GetNumSnippets());
			Package._Package->_RootModule->VisitAll([](const VerseLegacy::CSourceModule& Module)
			{
				for (const uLang::TSRef<VerseLegacy::ISourceSnippet>& Snippet : Module._SourceSnippets)
				{
					UE_LOGF(LogVerseTestIncremental, Display, "  %s", Snippet->GetPath().AsCString());
				}
				return true;
			});
		}
	}

	// Semantic analysis of the open project by the Legacy compiler copy, which reads it from disk
	void BuildLegacy()
	{
		if (ProjectFilePath.IsEmpty())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "No project is open. Use `open <project>` first.");
			return;
		}

		const FBuildRecord Record = LegacyBuild.Build(ProjectFilePath, BuildSettings);
		bLegacyBuildFailed |= !Record.bSucceeded;
		PrintBuild(Record);
	}

	// Prints the Ast the Legacy analyzer left of one package of the last `legacybuild`
	void PrintLegacyAst(const FString& PackageName) const
	{
		if (!LegacyBuild.HasProgram())
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Nothing has been built by the Legacy compiler yet. Use `legacybuild` first.");
			return;
		}

		uLang::CUTF8String Text;
		if (!LegacyBuild.PrintAst(ToUtf8String(PackageName), Text))
		{
			UE_LOGF(LogVerseTestIncremental, Display, "Usage: legacyast <package>, where package is one of:");
			for (const uLang::CUTF8String& Name : LegacyBuild.GetPackageNames())
			{
				UE_LOGF(LogVerseTestIncremental, Display, "  %s", Name.AsCString());
			}
			return;
		}

		TArray<FString> Lines;
		ToFString(Text).ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			UE_LOGF(LogVerseTestIncremental, Display, "%ls", *Line);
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
		UE_LOGF(LogVerseTestIncremental, Display, "  desugar        Parse and desugar every source file through the queries, without compiling.");
		UE_LOGF(LogVerseTestIncremental, Display, "  sema <package> Analyze one package through the queries. Lists what each source file declares, the type of");
		UE_LOGF(LogVerseTestIncremental, Display, "                 each data definition, what its names resolve to, and the members of each module.");
		UE_LOGF(LogVerseTestIncremental, Display, "  legacybuild    Analyze the project with the Legacy compiler copy, which reads it from disk:");
		UE_LOGF(LogVerseTestIncremental, Display, "                 no query runs and the overlay is not seen. What the queries are compared with.");
		UE_LOGF(LogVerseTestIncremental, Display, "  legacyast <package>");
		UE_LOGF(LogVerseTestIncremental, Display, "                 Print the Ast the Legacy analyzer left of one package of the last `legacybuild`.");
		UE_LOGF(LogVerseTestIncremental, Display, "  semacompare <package>");
		UE_LOGF(LogVerseTestIncremental, Display, "                 `sema`, then each fact of the package's data definitions next to what the Legacy analyzer");
		UE_LOGF(LogVerseTestIncremental, Display, "                 found in the last `legacybuild`: same, legacy only, or queries only.");
		UE_LOGF(LogVerseTestIncremental, Display, "  read <path>    Read one file through the query based compiler.");
		UE_LOGF(LogVerseTestIncremental, Display, "  overlay [dir]  Read the project's files from dir where it has one at the same relative path.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With no argument, removes the overlay.");
		UE_LOGF(LogVerseTestIncremental, Display, "  test [-parse] <path>");
		UE_LOGF(LogVerseTestIncremental, Display, "                 Run a .versetest file, or every one under a directory, with the Legacy test runner.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 Front end only. The tests compile against the packages of the open project.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With -parse, nothing is analyzed and only the asserts the parser alone decides are run.");
		UE_LOGF(LogVerseTestIncremental, Display, "  testcompare [-sema] [-results=<file>] <path>");
		UE_LOGF(LogVerseTestIncremental, Display, "                 Run the same files as `test -parse`, with the Legacy test runner and through the queries,");
		UE_LOGF(LogVerseTestIncremental, Display, "                 and list each assert the two do not agree on.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With -sema, run them as `test` does, and also count the assert_semantic_error asserts that");
		UE_LOGF(LogVerseTestIncremental, Display, "                 pass through the queries with the glitches Legacy has. For one file, list those that do not.");
		UE_LOGF(LogVerseTestIncremental, Display, "                 With -results, also write what every assert did to that file, for Scripts/TestMatrix.py.");
		UE_LOGF(LogVerseTestIncremental, Display, "  files          List the packages and source files of the last build.");
		UE_LOGF(LogVerseTestIncremental, Display, "  stats          Show one line per build so far: result and file reads.");
		UE_LOGF(LogVerseTestIncremental, Display, "  help           Show this list.");
		UE_LOGF(LogVerseTestIncremental, Display, "  exit           End the session.");
	}

	uLang::TSRef<FQueryFileSystem> FileSystem;

	// Lives as long as the host, so results survive between commands.
	FQuerySession QuerySession;

	// What BuildQuery reaches through GCurrentBuildHost
	FBuildHost BuildHost;

	// Where a relative path is looked for, in this order. Empty if not found.
	FString TestProjectsDirectory;
	FString RootDirectory;
	FString LaunchDirectory;

	// Absolute path of the open project file.
	uLang::CUTF8String ProjectFilePath;

	// Of every build and desugar
	const FBuildSettings BuildSettings;
	TArray<FBuildCommand> Builds;
	bool bDesugarFailed = false;
	bool bTestFailed = false;

	// The Legacy compiler copy's last analysis of the open project
	FLegacyBuild LegacyBuild;
	bool bLegacyBuildFailed = false;

	// What the last `sema` found of each data definition
	TArray<FSemaFact> SemaFacts;
};

static void PrintUsage()
{
	UE_LOGF(LogVerseTestIncremental, Display, "Usage: VerseTestIncremental [project] [-run=\"command;command;...\"] [-dialect=BPVerse]");
	UE_LOGF(LogVerseTestIncremental, Display, "");
	UE_LOGF(LogVerseTestIncremental, Display, "With -dialect=BPVerse, every package is compiled as BPVerse.");
	UE_LOGF(LogVerseTestIncremental, Display, "With -run, the commands are executed in order and the program exits. Without it, commands are read from");
	UE_LOGF(LogVerseTestIncremental, Display, "standard input until `exit`.");
}

AUTORTFM_DISABLE int main(int ArgC, char* ArgV[])
{
	FPlatformMisc::CacheLaunchDir();

	FCommandLine::Set(*FCommandLine::BuildFromArgV(nullptr, ArgC, ArgV, nullptr));

	GPrintLogCategory = false;
	GPrintLogVerbosity = false;
	GError = FPlatformOutputDevices::GetError();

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

	VerseLegacy::CommandLine::Init(ArgC, ArgV);

	bool bHasRunSwitch = false;
	FString Script;
	VerseLegacy::EVerseDialect Dialect = VerseLegacy::EVerseDialect::Standard;
	for (const uLang::CUTF8String& Switch : VerseLegacy::CommandLine::Get()._Switches)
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
		if (uLang::CmdLineUtils::ParseSwitchValue(Switch, "dialect", Value))
		{
			const uLang::TOptional<VerseLegacy::EVerseDialect> Parsed = VerseLegacy::ToVerseDialect(Value);
			if (!Parsed)
			{
				UE_LOGF(LogVerseTestIncremental, Display, "Unknown dialect `%ls`. Use Standard or BPVerse.", *ToFString(Value));
				return 1;
			}
			Dialect = *Parsed;
		}
	}

	BindRegisteredNessTypes();

	FBuildSettings BuildSettings;
	BuildSettings.Dialect = Dialect;
	FSession Session(BuildSettings);

	if (VerseLegacy::CommandLine::Get()._Tokens.Num() > 0)
	{
		if (!Session.Open(ToFString(VerseLegacy::CommandLine::Get()._Tokens[0])))
		{
			return 1;
		}
	}

	if (bHasRunSwitch)
	{
		// The exit code says whether every build and desugar succeeded.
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
		return Session.HasFailure() ? 1 : 0;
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
