// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/AstProjectSource.h"

#include "Compiler/AstSerializer.h"
#include "Compiler/ParseQueries.h"
#include "Compiler/ProjectQueries.h"

#include "Memory/MemoryView.h"

#include "Compiler/Inc/SourceProject/PackageRole.h"
#include "Compiler/Inc/SourceProject/VerseScope.h"

FQueryAstProjectSource::FQueryAstProjectSource(IQueryContext& InContext, const uLang::CUTF8String& InProjectPath, uint32 InUploadedAtFNVersion, const FVstFilterSettings& InFilterSettings)
	: Context(InContext)
	, ProjectPath(InProjectPath)
	, UploadedAtFNVersion(InUploadedAtFNVersion)
	, FilterSettings(InFilterSettings)
{
}

uLang::TSRef<VerseInc::CAstProject> FQueryAstProjectSource::MakeAstProject(uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics, VerseInc::EVerseDialect Dialect) const
{
	const FProjectLayout* Layout = Context.Execute(ProjectLayoutQuery, ProjectPath).Get();
	const FDesugaredProject* Project = Context.Execute(DesugarProjectQuery, ProjectPath, UploadedAtFNVersion, Dialect, FilterSettings).Get();
	check(Layout != nullptr && Project != nullptr);

	// The project file's are reported with the project
	AppendGlitches(Project->Glitches, Layout->Glitches.Num(), Diagnostics);

	uLang::TSRef<VerseInc::CAstProject> AstProject = uLang::TSRef<VerseInc::CAstProject>::New(Project->Name);
	AstProject->ReserveCompilationUnits(Project->CompilationUnits.Num());

	// Every package first, as a package of a unit may depend on one that comes later in it
	TMap<FIoHash, uLang::TSRef<VerseInc::CAstPackage>> PackageByHandle;
	for (const TQueryHandle<FCompilationUnit>& UnitHandle : Project->CompilationUnits)
	{
		for (const FCompilationUnitPackage& UnitPackage : UnitHandle.Get()->Packages)
		{
			PackageByHandle.Add(UnitPackage.Package.Identity, MakePackage(*UnitPackage.Package.Get(), *Layout, Dialect, Symbols, Diagnostics));
		}
	}

	for (const TQueryHandle<FCompilationUnit>& UnitHandle : Project->CompilationUnits)
	{
		uLang::TSRef<VerseInc::CAstCompilationUnit> Unit = uLang::TSRef<VerseInc::CAstCompilationUnit>::New();
		for (const FCompilationUnitPackage& UnitPackage : UnitHandle.Get()->Packages)
		{
			uLang::TSRef<VerseInc::CAstPackage> Package = PackageByHandle.FindChecked(UnitPackage.Package.Identity);
			for (const TQueryHandle<FDesugaredPackage>& Dependency : UnitPackage.Dependencies)
			{
				Package->_Dependencies.Add(PackageByHandle.FindChecked(Dependency.Identity).Get());
			}

			Package->_CompilationUnit = Unit.Get();
			Unit->AppendPackage(uLang::Move(Package));
		}

		AstProject->AppendCompilationUnit(uLang::Move(Unit));
	}

	return AstProject;
}

uLang::TSRef<VerseInc::CAstPackage> FQueryAstProjectSource::MakePackage(const FDesugaredPackage& Package, const FProjectLayout& Layout, VerseInc::EVerseDialect Dialect, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const
{
	const FPackageSettings* Settings = Package.Settings.Get();
	const VerseInc::CSourcePackage::SSettings& PackageSettings = Settings->Settings;

	// A BPVerse build compiles every package as BPVerse
	const VerseInc::EVerseDialect PackageDialect = Dialect == VerseInc::EVerseDialect::BPVerse ? VerseInc::EVerseDialect::BPVerse : Package.Dialect.Get()->Dialect;

	uLang::TSRef<VerseInc::CAstPackage> AstPackage = uLang::TSRef<VerseInc::CAstPackage>::New(
		Settings->Name,
		PackageSettings._VersePath,
		PackageSettings._VerseScope,
		PackageDialect,
		PackageSettings._Role,
		Package.EffectiveVerseVersion,
		Package.UploadedAtFNVersion,
		PackageSettings._VniDestDir.IsSet(),
		PackageSettings._bTreatModulesAsImplicit,
		PackageSettings._bAllowExperimental,
		PackageSettings._bEnableAssetRedirectorReflection,
		PackageSettings._DefaultAssetAccessSpecifier,
		PackageSettings._AdditionalScopedAccessPaths,
		PackageSettings._bEnableVNI,
		PackageSettings._RootModuleScopes);

	// The module tree's are reported with the project
	int32 NumModuleGlitches = 0;
	for (const FProjectPackage& LayoutPackage : Layout.Packages)
	{
		if (LayoutPackage.Settings.Identity == Package.Settings.Identity)
		{
			if (const FPackageModules* Modules = Context.Execute(PackageModulesQuery, LayoutPackage.Settings, LayoutPackage.Files, UploadedAtFNVersion).Get())
			{
				NumModuleGlitches = Modules->Glitches.Num();
			}
			break;
		}
	}
	AppendGlitches(Package.Glitches, NumModuleGlitches, Diagnostics);

	const FParseSettings ParseSettings{Package.EffectiveVerseVersion, Package.UploadedAtFNVersion};
	const bool bFilter = PackageSettings._VerseScope != VerseInc::EVerseScope::PublicUser;

	// Compiled from its digest?
	if (!Package.Digest.Identity.IsZero())
	{
		if (uLang::TSPtr<VerseInc::CExprSnippet> Digest = MakeSnippet(Package.Digest, ParseSettings, bFilter, Symbols, Diagnostics))
		{
			AstPackage->AppendMember(Digest.AsRef());
		}
	}

	// Root module
	else if (const FDesugaredModule* RootModule = Package.RootModule.Get())
	{
		AppendModuleMembers(*RootModule, ParseSettings, bFilter, *AstPackage, nullptr, Symbols, Diagnostics);
	}

	return AstPackage;
}

void FQueryAstProjectSource::AppendModuleMembers(const FDesugaredModule& Module, const FParseSettings& ParseSettings, bool bFilter, VerseInc::CAstPackage& Package, VerseInc::CExprModuleDefinition* ModuleDefinition, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const
{
	for (const TQueryHandle<FDesugaredSnippet>& SnippetHandle : Module.Snippets)
	{
		uLang::TSPtr<VerseInc::CExprSnippet> Snippet = MakeSnippet(SnippetHandle, ParseSettings, bFilter, Symbols, Diagnostics);
		if (!Snippet)
		{
			continue;
		}

		if (ModuleDefinition)
		{
			ModuleDefinition->AppendMember(Snippet.AsRef());
		}
		else
		{
			Package.AppendMember(Snippet.AsRef());
		}
	}

	for (const TQueryHandle<FDesugaredModule>& SubmoduleHandle : Module.Submodules)
	{
		const FDesugaredModule* Submodule = SubmoduleHandle.Get();
		if (Submodule == nullptr)
		{
			continue;
		}

		uLang::TSRef<VerseInc::CExprModuleDefinition> Definition = uLang::TSRef<VerseInc::CExprModuleDefinition>::New(Submodule->Name);
		Definition->_bLegacyPublic = Submodule->bLegacyPublic;
		AppendModuleMembers(*Submodule, ParseSettings, bFilter, Package, Definition.Get(), Symbols, Diagnostics);

		if (ModuleDefinition)
		{
			ModuleDefinition->AppendMember(uLang::Move(Definition));
		}
		else
		{
			Package.AppendMember(uLang::Move(Definition));
		}
	}
}

uLang::TSPtr<VerseInc::CExprSnippet> FQueryAstProjectSource::MakeSnippet(const TQueryHandle<FDesugaredSnippet>& Handle, const FParseSettings& ParseSettings, bool bFilter, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const
{
	const FDesugaredSnippet* Desugared = Handle.Get();
	if (Desugared == nullptr || !Desugared->Ast._Root)
	{
		return nullptr;
	}

	// The Vst's were reported when the toolchain was given the Vsts
	const uLang::CUTF8String& Path = Desugared->Ast._Root->_Path;
	TQueryHandle<FParsedSnippet> Parsed = Context.Execute(ParseSnippetQuery, Context.ReadFile(Path), Path, ParseSettings);
	if (bFilter)
	{
		Parsed = Context.Execute(FilterSnippetQuery, Parsed, FilterSettings);
	}
	const FParsedSnippet* ParsedSnippet = Parsed.Get();
	AppendGlitches(Desugared->Glitches, ParsedSnippet ? ParsedSnippet->Glitches.Num() : 0, Diagnostics);

	// Analysis changes the Ast, so it gets a copy, with its names interned
	const ::TArray64<uint8> Bytes = VerseInc::SaveAstSnippet(Desugared->Ast);

	return VerseInc::LoadAstSnippet(MakeMemoryView(Bytes), &Symbols)._Root;
}

void FQueryAstProjectSource::AppendGlitches(const TArray<FGlitchRecord>& Glitches, int32 NumSkipped, VerseInc::CDiagnostics& Diagnostics) const
{
	for (int32 i = NumSkipped; i < Glitches.Num(); ++i)
	{
		Diagnostics.AppendGlitch(MakeGlitch(Glitches[i]));
	}
}
