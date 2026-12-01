// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/SemanticQueries.h"

#include "Compiler/FilterQueries.h"
#include "Compiler/ParseQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"

#include "Templates/UnrealTemplate.h"

#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/SourceProject/PackageRole.h"
#include "uLang/SourceProject/SourceProject.h"
#include "uLang/SourceProject/VerseScope.h"
#include "uLang/SourceProject/VerseVersion.h"

static const FQueryRegistration GSemanticBuildQueryRegistration(&SemanticBuildQuery, "SemanticBuildQuery", 1);

/** Gives every source snippet its Vst from the parse and filter queries, and reports their glitches */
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

				// The toolchain clones it, so the one in the handle is not changed
				SourceSnippet->SetVst(Snippet->Vst._Root.AsRef());
			}
			return true;
		});
	}
}

void SemanticBuildQuery(IQueryContext& Context, TOutputHandle<FSemanticRecord> OutHandle, uLang::CUTF8String ProjectPath, FBuildSettings Settings)
{
	check(GCurrentBuildHost != nullptr);

	FSemanticRecord Record;

	// Stop-gap until we reference VST queries directly
	const uLang::TSRef<uLang::CDiagnostics> ProjectDiagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	const uLang::TSPtr<uLang::CSourceFileProject> Project = MakeProject(Context, ProjectPath, *ProjectDiagnostics);
	if (!Project || ProjectDiagnostics->HasErrors())
	{
		OutHandle.Finalize(MoveTemp(Record));
		return;
	}

	// Vsts from the parse and filter queries
	const uLang::TSRef<uLang::CDiagnostics> Diagnostics = uLang::TSRef<uLang::CDiagnostics>::New();
	SetSnippetVsts(Context, *Project, Settings, *Diagnostics);

	// As CToolchain::BuildProject, nothing is compiled if a snippet has a syntax error
	if (Diagnostics->HasErrors())
	{
		for (const uLang::TSRef<uLang::SGlitch>& Glitch : Diagnostics->GetGlitches())
		{
			Record.Glitches.Add(MakeGlitchRecord(*Glitch));
		}
		OutHandle.Finalize(MoveTemp(Record));
		return;
	}

	uLang::SBuildParams Params;
	Params._bSemanticAnalysisOnly = true;
	Params._bGenerateDigests = false;
	Params._bGenerateCode = false;
	Params._LinkType = uLang::SBuildParams::ELinkParam::Skip;
	Params._TargetVM = Settings.bTargetVerseVM ? uLang::SBuildParams::EWhichVM::VerseVM : uLang::SBuildParams::EWhichVM::BPVM;
	Params._bUObjectLeniency = Settings.bUObjectLeniency;
	Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;
	Params._UploadedAtFNVersion = Settings.UploadedAtFNVersion;

	// CProgramBuildManager::Build, with the toolchain told to use the Vsts set above
	uLang::SBuildContext BuildContext(Diagnostics);
	BuildContext._Params = Params;
	BuildContext.bCloneValidSnippetVsts = true;

	uLang::CProgramBuildManager& BuildManager = *GCurrentBuildHost->BuildManager;
	BuildManager.SetSourceProject(Project.AsRef());
	BuildManager.ResetSemanticProgram();
	const uLang::SBuildResults Results = BuildManager.BuildProject(*Project, BuildContext);

	Record.bSucceeded = !Results.HasFailure();
	for (const uLang::TSRef<uLang::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Record.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Record));
}
