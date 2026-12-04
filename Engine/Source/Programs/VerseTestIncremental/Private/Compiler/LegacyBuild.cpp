// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/LegacyBuild.h"

#include "Compiler/GlitchRecord.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/HostServices/FileSystem.h"
#include "Compiler/Legacy/Parser/ParserPass.h"
#include "Compiler/Legacy/SemanticAnalyzer/SemanticAnalyzerPass.h"
#include "Compiler/Legacy/Semantics/AstPrinter.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/SourceProject/SourceFileProject.h"
#include "Compiler/Legacy/SourceProject/SourceProject.h"
#include "Compiler/Legacy/Toolchain/ProgramBuildManager.h"

struct FLegacyBuild::FImpl
{
	uLang::TSPtr<VerseLegacy::CProgramBuildManager> BuildManager;
	uLang::TSPtr<VerseLegacy::CSourceFileProject> Project;
};

FLegacyBuild::FLegacyBuild()
	: Impl(MakeUnique<FImpl>())
{
}

FLegacyBuild::~FLegacyBuild() = default;

FBuildRecord FLegacyBuild::Build(const uLang::CUTF8String& ProjectPath, const FBuildSettings& Settings)
{
	checkf(Settings.bTargetVerseVM, TEXT("Targeting the BPVM is unsupported. The Legacy copy is compiled for the Verse VM only."));

	Reset();

	FBuildRecord Record;
	const uLang::TSRef<VerseLegacy::CDiagnostics> Diagnostics = uLang::TSRef<VerseLegacy::CDiagnostics>::New();
	const uLang::TSRef<VerseLegacy::CSourceFileProject> Project = uLang::TSRef<VerseLegacy::CSourceFileProject>::New(
		ProjectPath, uLang::TSRef<VerseLegacy::CFileSystem>::New(), Diagnostics);
	Record.NumPackages = Project->_Packages.Num();
	Record.NumSnippets = Project->GetNumSnippets();

	bool bCompiled = false;
	if (!Diagnostics->HasErrors())
	{
		// Front end only: a parser and a semantic analyzer, and no assembler.
		VerseLegacy::SBuildManagerParams ManagerParams;
		ManagerParams._ToolchainOverrides.Parser = uLang::TSPtr<VerseLegacy::IParserPass>(uLang::TSPtr<VerseLegacy::CParserPass>::New());
		ManagerParams._ToolchainOverrides.SemanticAnalyzer = uLang::TSPtr<VerseLegacy::ISemanticAnalyzerPass>(uLang::TSPtr<VerseLegacy::CSemanticAnalyzerPass>::New());
		const uLang::TSRef<VerseLegacy::CProgramBuildManager> BuildManager = uLang::TSRef<VerseLegacy::CProgramBuildManager>::New(ManagerParams);

		VerseLegacy::SBuildContext BuildContext(Diagnostics);
		BuildContext._Params._bSemanticAnalysisOnly = true;
		BuildContext._Params._bGenerateDigests = false;
		BuildContext._Params._bGenerateCode = false;
		BuildContext._Params._LinkType = VerseLegacy::SBuildParams::ELinkParam::Skip;
		BuildContext._Params._TargetVM = VerseLegacy::SBuildParams::EWhichVM::VerseVM;
		BuildContext._Params._bUObjectLeniency = Settings.bUObjectLeniency;
		BuildContext._Params._bQualifyIdentifiers = Settings.bQualifyIdentifiers;
		BuildContext._Params._UploadedAtFNVersion = Settings.UploadedAtFNVersion;
		BuildContext._Params._Dialect = Settings.Dialect;

		BuildManager->SetSourceProject(Project);
		bCompiled = !BuildManager->BuildProject(*Project, BuildContext).HasFailure();

		Impl->BuildManager = BuildManager;
		Impl->Project = Project;
	}

	Record.NumErrors = Diagnostics->GetErrorNum();
	Record.NumWarnings = Diagnostics->GetWarningNum();
	Record.bSucceeded = bCompiled && Record.NumErrors == 0;
	for (const uLang::TSRef<VerseLegacy::SGlitch>& Glitch : Diagnostics->GetGlitches())
	{
		Record.Glitches.Add(MakeGlitchRecord(*Glitch));
	}
	return Record;
}

void FLegacyBuild::Reset()
{
	Impl->BuildManager.Reset();
	Impl->Project.Reset();
}

bool FLegacyBuild::HasProgram() const
{
	return Impl->BuildManager && Impl->BuildManager->GetProgramContext()._Program->_AstProject;
}

TArray<uLang::CUTF8String> FLegacyBuild::GetPackageNames() const
{
	TArray<uLang::CUTF8String> Names;
	if (Impl->Project)
	{
		for (const VerseLegacy::CSourceProject::SPackage& Package : Impl->Project->_Packages)
		{
			Names.Add(Package._Package->GetName());
		}
	}
	return Names;
}

bool FLegacyBuild::PrintAst(const uLang::CUTF8String& PackageName, uLang::CUTF8String& OutText) const
{
	if (!HasProgram())
	{
		return false;
	}

	const VerseLegacy::CSemanticProgram& Program = *Impl->BuildManager->GetProgramContext()._Program;
	const VerseLegacy::CAstPackage* Package = Program._AstProject->FindPackageByName(PackageName);
	if (Package == nullptr)
	{
		return false;
	}

	OutText = VerseLegacy::PrintAst(Program, *Package);
	return true;
}
