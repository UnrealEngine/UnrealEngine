// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/Ast/AstName.h"
#include "Compiler/AstSerializer.h"
#include "Compiler/FilterQueries.h"
#include "Compiler/GlitchRecord.h"
#include "Compiler/ParseQueries.h"
#include "Compiler/ProjectQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// A snippet's Ast and what was reported while producing it. Ast is null if the Vst has errors.
struct FDesugaredSnippet
{
	VerseInc::SAstSnippet Ast;

	// The names the Ast's nodes refer to. Null if Ast is.
	TQueryHandle<VerseInc::CAstNameList> Names;

	// Those of the Vst, then the desugarer's
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FDesugaredSnippet, void, Ast, Names, Glitches);

// A node of a desugared snippet. Null if _Snippet is null.
struct SAstNodeRef
{
	TQueryHandle<FDesugaredSnippet> _Snippet;
	VerseInc::SAstNodeId _Id;

	bool IsNull() const { return _Snippet.Identity.IsZero(); }

	const VerseInc::CExpressionBase* Get() const;
};
NESS_REFLECT_STRUCT(, SAstNodeRef, void, _Snippet, _Id);

// The ref of Node, a node under Ancestor
SAstNodeRef MakeAstNodeRef(const SAstNodeRef& Ancestor, const VerseInc::CExpressionBase& Node);

// The Ast of one snippet. Vst is the parse or filter output, and Settings are those of the snippet's package.
// A Vst with errors is not desugared.
void DesugarSnippetQuery(IQueryContext& Context, TOutputHandle<FDesugaredSnippet> OutHandle, TQueryHandle<FParsedSnippet> Vst, FParseSettings Settings);

// A module of a package and what is in it. Its members are its snippets, then its submodules.
struct FDesugaredModule
{
	// Empty for the root module of a package
	uLang::CUTF8String Name;

	// The module has a .vmodule file, which makes it public
	bool bLegacyPublic = false;

	TArray<TQueryHandle<FDesugaredSnippet>> Snippets;
	TArray<TQueryHandle<FDesugaredModule>> Submodules;
};
NESS_REFLECT_STRUCT(, FDesugaredModule, void, Name, bLegacyPublic, Snippets, Submodules);

// The module Layout describes.
// The settings are those of the module's package: its snippets are filtered if bFilter, as FilterSnippetQuery says.
void DesugarModuleQuery(IQueryContext& Context, TOutputHandle<FDesugaredModule> OutHandle, TQueryHandle<FModuleLayout> Layout, FParseSettings ParseSettings, bool bFilter, FVstFilterSettings FilterSettings);

// A package and what is in it. Its members are those of its root module, or its digest alone.
struct FDesugaredPackage
{
	TQueryHandle<FPackageSettings> Settings;

	// The package's own, or BPVerse in a BPVerse build.
	TQueryHandle<FPackageDialect> Dialect;

	uint32 EffectiveVerseVersion = 0;

	// The package's own, or else the build's
	uint32 UploadedAtFNVersion = 0;

	// Null if the package is compiled from its digest
	TQueryHandle<FDesugaredModule> RootModule;

	// Null if the package is compiled from its source
	TQueryHandle<FDesugaredSnippet> Digest;

	// Those of the module tree, then the desugarer's. Not those of the snippets.
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FDesugaredPackage, void, Settings, Dialect, EffectiveVerseVersion, UploadedAtFNVersion, RootModule, Digest, Glitches);

// The package of the three handles, which are those of one FProjectPackage.
// UploadedAtFNVersion is the build's. An external package that has a digest is compiled from it, as the toolchain does.
void DesugarPackageQuery(IQueryContext& Context, TOutputHandle<FDesugaredPackage> OutHandle, TQueryHandle<FPackageSettings> Settings, TQueryHandle<FPackageFiles> Files, TQueryHandle<FPackageDialect> Dialect, uint32 UploadedAtFNVersion, FVstFilterSettings FilterSettings);

// A package of a compilation unit
struct FCompilationUnitPackage
{
	TQueryHandle<FDesugaredPackage> Package;

	// The packages of the project it depends on, in the order of its dependency list
	TArray<TQueryHandle<FDesugaredPackage>> Dependencies;
};
NESS_REFLECT_STRUCT(, FCompilationUnitPackage, void, Package, Dependencies);

// Packages that are compiled together: one package, or several that depend on each other
struct FCompilationUnit
{
	TArray<FCompilationUnitPackage> Packages;
};
NESS_REFLECT_STRUCT(, FCompilationUnit, void, Packages);

struct FDesugaredProject
{
	uLang::CUTF8String Name;

	// A unit comes after the units it depends on
	TArray<TQueryHandle<FCompilationUnit>> CompilationUnits;

	// Those of the project file, then the desugarer's. Not those of the packages.
	TArray<FGlitchRecord> Glitches;
};
NESS_REFLECT_STRUCT(, FDesugaredProject, void, Name, CompilationUnits, Glitches);

// The project of the project file at ProjectPath. The other arguments are the build's.
// If BuildDialect is BPVerse every package is BPVerse.
void DesugarProjectQuery(IQueryContext& Context, TOutputHandle<FDesugaredProject> OutHandle, uLang::CUTF8String ProjectPath, uint32 UploadedAtFNVersion, VerseLegacy::EVerseDialect BuildDialect, FVstFilterSettings FilterSettings);
