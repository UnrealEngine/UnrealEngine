// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/DesugarQueries.h"
#include "Compiler/FilterQueries.h"
#include "Compiler/GlitchRecord.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "IO/IoHash.h"

#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Inc/SemanticAnalyzer/Desugarer.h"

class FQueryAstProjectSource final : public VerseInc::IAstProjectSource
{
public:
	FQueryAstProjectSource(IQueryContext& InContext, const uLang::CUTF8String& InProjectPath, uint32 InUploadedAtFNVersion, const FVstFilterSettings& InFilterSettings);

	virtual uLang::TSRef<VerseInc::CAstProject> MakeAstProject(uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics, VerseInc::EVerseDialect Dialect) const override;

private:
	uLang::TSRef<VerseInc::CAstPackage> MakePackage(const FDesugaredPackage& Package, const FProjectLayout& Layout, VerseInc::EVerseDialect Dialect, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const;

	void AppendModuleMembers(const FDesugaredModule& Module, const FParseSettings& ParseSettings, bool bFilter, VerseInc::CAstPackage& Package, VerseInc::CExprModuleDefinition* ModuleDefinition, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const;

	uLang::TSPtr<VerseInc::CExprSnippet> MakeSnippet(const TQueryHandle<FDesugaredSnippet>& Handle, const FParseSettings& ParseSettings, bool bFilter, uLang::CSymbolTable& Symbols, VerseInc::CDiagnostics& Diagnostics) const;

	void AppendGlitches(const TArray<FGlitchRecord>& Glitches, int32 NumSkipped, VerseInc::CDiagnostics& Diagnostics) const;

	/** Context the queries run in */
	IQueryContext& Context;

	/** Absolute path of the project file */
	uLang::CUTF8String ProjectPath;

	/** The build's uploaded-at FN version */
	uint32 UploadedAtFNVersion;

	/** Filter of the build's Vsts */
	FVstFilterSettings FilterSettings;
};
