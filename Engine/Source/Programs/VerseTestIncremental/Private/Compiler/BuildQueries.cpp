// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/BuildQueries.h"

#include "Compiler/FilterQueries.h"
#include "Compiler/ParseQueries.h"
#include "Compiler/ProjectQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"
#include "Templates/UnrealTemplate.h"

#include "uLang/Common/Text/FilePathUtils.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/SourceProject/PackageRole.h"
#include "uLang/SourceProject/SourceProject.h"
#include "uLang/SourceProject/VerseScope.h"
#include "uLang/SourceProject/VerseVersion.h"

// 1 - initial version
// 2 - takes FBuildSettings, and gives the toolchain Vsts from the parse and filter queries
// 3 - reports the glitches of the parse and filter queries, and does not compile after a syntax error
// 4 - FBuildRecord carries every glitch of the build
// 5 - makes the source project from the project layout query
static const FQueryRegistration GBuildQueryRegistration(&BuildQuery, "BuildQuery", 5);

FBuildHost* GCurrentBuildHost = nullptr;

// Gives every source snippet its Vst from the parse and filter queries, so that the toolchain does not parse it,
// and reports the glitches of those queries to Diagnostics.
// A snippet whose file cannot be parsed is left alone, for the toolchain to report. Digests are left alone too.
static void SetSnippetVsts(IQueryContext& Context, const uLang::CSourceProject& Project, const FBuildSettings& Settings, uLang::CDiagnostics& Diagnostics)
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
				TQueryHandle<FParsedSnippet> Parsed = Context.Execute(ParseSnippetQuery, SourceSnippet->GetPath(), ParseSettings);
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
static uLang::TSPtr<uLang::CSourceFileProject> MakeProject(IQueryContext& Context, const uLang::CUTF8String& ProjectPath, uLang::CDiagnostics& Diagnostics)
{
	const FProjectLayout* Layout = Context.Execute(ProjectLayoutQuery, ProjectPath).Get();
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
	for (const TQueryHandle<FPackageLayout>& PackageHandle : Layout->Packages)
	{
		if (const FPackageLayout* Package = PackageHandle.Get())
		{
			PackageDescs.Add(Package->Desc);
			PackagesReadOnly.Add(Package->bReadOnly);
		}
	}

	const uLang::TSRef<uLang::CDiagnostics> ProjectDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	const uLang::TSRef<uLang::CSourceFileProject> Project = uLang::TSRef<uLang::CSourceFileProject>::New(
		uLang::FilePathUtils::GetNameFromFileOrDir(ProjectPath), GCurrentBuildHost->FileSystem, PackageDescs, ProjectDiagnostics, /*bValkyrieSource =*/false);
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

void BuildQuery(IQueryContext& Context, TOutputHandle<FBuildRecord> OutHandle, uLang::CUTF8String ProjectPath, FBuildSettings Settings)
{
	check(GCurrentBuildHost != nullptr);

	FBuildRecord Record;
	uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();

	const uLang::TSPtr<uLang::CSourceFileProject> Project = MakeProject(Context, ProjectPath, *Diagnostics);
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

			uLang::CProgramBuildManager& BuildManager = *GCurrentBuildHost->BuildManager;
			BuildManager.SetSourceProject(Project.AsRef());
			BuildManager.ResetSemanticProgram();
			const uLang::SBuildResults Results = BuildManager.BuildProject(*Project, BuildContext);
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

	GCurrentBuildHost->LastProject = Project;

	OutHandle.Finalize(MoveTemp(Record));
}
