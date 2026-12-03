// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/SemanticQueries.h"

#include "Compiler/AstProjectSource.h"
#include "Compiler/FilterQueries.h"
#include "Compiler/ParseQueries.h"
#include "QueryEngine/QueryRegistry.h"

#include "Misc/AssertionMacros.h"

#include "Templates/UnrealTemplate.h"

#include "Compiler/Inc/CompilerPasses/CompilerTypes.h"
#include "Compiler/Inc/SourceProject/PackageRole.h"
#include "Compiler/Inc/SourceProject/SourceProject.h"
#include "Compiler/Inc/SourceProject/VerseScope.h"
#include "Compiler/Inc/SourceProject/VerseVersion.h"

// 1 - initial version
// 2 - gives the toolchain the build's dialect
static const FQueryRegistration GSemanticBuildQueryRegistration(&SemanticBuildQuery, "SemanticBuildQuery", 2);

/** Gives every source snippet its Vst from the parse and filter queries, and reports their glitches */
static void SetSnippetVsts(IQueryContext& Context, const VerseInc::CSourceProject& Project, const FBuildSettings& Settings, VerseInc::CDiagnostics& Diagnostics)
{
	const FVstFilterSettings FilterSettings{Settings.bTargetVerseVM, Settings.bUObjectLeniency, Settings.bQualifyIdentifiers};

	for (const VerseInc::CSourceProject::SPackage& Package : Project._Packages)
	{
		const VerseInc::CSourcePackage::SSettings& PackageSettings = Package._Package->GetSettings();
		if (PackageSettings._Role == VerseInc::ExternalPackageRole && Package._Package->_Digest.IsSet())
		{
			continue;
		}

		// As CToolchain::FillInVst works them out
		const FParseSettings ParseSettings{
			PackageSettings._VerseVersion.Get(VerseInc::Verse::Version::Default),
			PackageSettings.GetUploadedAtFNVersion(Settings.UploadedAtFNVersion)};
		const bool bFilter = PackageSettings._VerseScope != VerseInc::EVerseScope::PublicUser;

		Package._Package->_RootModule->VisitAll([&Context, &ParseSettings, &FilterSettings, &Diagnostics, bFilter](const VerseInc::CSourceModule& Module)
		{
			for (const uLang::TSRef<VerseInc::ISourceSnippet>& SourceSnippet : Module._SourceSnippets)
			{
				const uLang::CUTF8String SnippetPath = SourceSnippet->GetPath();
				TQueryHandle<FParsedSnippet> Parsed = Context.Execute(ParseSnippetQuery, Context.ReadFile(SnippetPath), SnippetPath, ParseSettings);
				if (bFilter)
				{
					Parsed = Context.Execute(FilterSnippetQuery, Parsed, FilterSettings);
				}

				const FParsedSnippet* Snippet = Parsed.Get();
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
	checkf(Settings.bTargetVerseVM, TEXT("Targeting the BPVM is unsupported. The query based compiler targets the Verse VM only."));

	check(GCurrentBuildHost != nullptr);

	FSemanticRecord Record;

	// Stop-gap until we reference VST queries directly
	const uLang::TSRef<VerseInc::CDiagnostics> ProjectDiagnostics = uLang::TSRef<VerseInc::CDiagnostics>::New();
	const uLang::TSPtr<VerseInc::CSourceFileProject> Project = MakeProject(Context, ProjectPath, *ProjectDiagnostics);
	if (!Project || ProjectDiagnostics->HasErrors())
	{
		OutHandle.Finalize(MoveTemp(Record));
		return;
	}

	// Vsts from the parse and filter queries
	const uLang::TSRef<VerseInc::CDiagnostics> Diagnostics = uLang::TSRef<VerseInc::CDiagnostics>::New();
	SetSnippetVsts(Context, *Project, Settings, *Diagnostics);

	// As CToolchain::BuildProject, nothing is compiled if a snippet has a syntax error
	if (Diagnostics->HasErrors())
	{
		for (const uLang::TSRef<VerseInc::SGlitch>& Glitch : Diagnostics->GetGlitches())
		{
			Record.Glitches.Add(MakeGlitchRecord(*Glitch));
		}
		OutHandle.Finalize(MoveTemp(Record));
		return;
	}

	VerseInc::SBuildParams Params;
	Params._bSemanticAnalysisOnly = true;
	Params._bGenerateDigests = false;
	Params._bGenerateCode = false;
	Params._LinkType = VerseInc::SBuildParams::ELinkParam::Skip;
	Params._TargetVM = Settings.bTargetVerseVM ? VerseInc::SBuildParams::EWhichVM::VerseVM : VerseInc::SBuildParams::EWhichVM::BPVM;
	Params._bUObjectLeniency = Settings.bUObjectLeniency;
	Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;
	Params._UploadedAtFNVersion = Settings.UploadedAtFNVersion;
	Params._Dialect = Settings.Dialect;

	// CProgramBuildManager::Build, with the toolchain told to use the Vsts set above
	VerseInc::SBuildContext BuildContext(Diagnostics);
	BuildContext._Params = Params;
	BuildContext.bCloneValidSnippetVsts = true;

	// The Ast is that of the desugar queries
	const FQueryAstProjectSource AstProjectSource(Context, ProjectPath, Settings.UploadedAtFNVersion, FVstFilterSettings{Settings.bTargetVerseVM, Settings.bUObjectLeniency, Settings.bQualifyIdentifiers});
	BuildContext._AstProjectSource = &AstProjectSource;

	VerseInc::CProgramBuildManager& BuildManager = *GCurrentBuildHost->BuildManager;
	BuildManager.SetSourceProject(Project.AsRef());
	BuildManager.ResetSemanticProgram();
	const VerseInc::SBuildResults Results = BuildManager.BuildProject(*Project, BuildContext);

	Record.bSucceeded = !Results.HasFailure();
	for (const uLang::TSRef<VerseInc::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Record.Glitches.Add(MakeGlitchRecord(*Glitch));
	}

	OutHandle.Finalize(MoveTemp(Record));
}
