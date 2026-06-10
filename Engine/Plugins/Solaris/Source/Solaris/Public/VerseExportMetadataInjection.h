// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/Set.h"
#include "uLang/CompilerPasses/ApiLayerInjections.h"
#include "uLang/Semantics/Expression.h"

namespace uLang { class CDiagnostics; class CClass; class CDefinition; }

/**
 * AST visitor that walks user-package expressions to find references to definitions
 * annotated with @export_metadata, and records the metadata in build diagnostics.
 */
struct AUTORTFM_DISABLE FVerseExportMetadataVisitor : public uLang::SAstVisitor
{
	virtual ~FVerseExportMetadataVisitor() = default;

	FVerseExportMetadataVisitor(
		const uLang::TSRef<uLang::CSemanticProgram>& InProgram,
		uLang::CDiagnostics& InDiagnostics,
		const uLang::CClass* InExportMetadataClass);

	//~ Begin SAstVisitor interface
	virtual void Visit(const char* FieldName, uLang::CAstNode& AstNode) override
	{
		VisitElement(AstNode);
	}
	virtual void VisitElement(uLang::CAstNode& AstNode) override;
	//~ End SAstVisitor interface

	// Perf counters populated during a single Ingest pass; read by the caller
	// for the summary log line.
	int32 NodesVisited = 0;
	int32 AttributesExtracted = 0;

private:
	void CheckDefinitionForExportMetadata(const uLang::CDefinition& Definition, const uLang::CAstNode& UseNode);

	uLang::TSRef<uLang::CSemanticProgram> _Program;
	uLang::CDiagnostics& _Diagnostics;
	const uLang::CClass* _ExportMetadataClass;
	TSet<const uLang::CAstNode*> _VisitedNodes;
};

/**
 * Intra-semantic-analysis injection that detects references to @export_metadata-annotated
 * definitions in user code and records the metadata in build diagnostics. Runs after the
 * Code semantic pass when all expressions are resolved.
 */
class AUTORTFM_DISABLE FVerseExportMetadataInjection : public uLang::IIntraSemAnalysisInjection
{
public:
	//~ Begin IIntraSemAnalysisInjection interface
	SOLARIS_API virtual bool Ingest(
		const uLang::SIntraSemInjectArgs& Args,
		const uLang::SProgramContext& ProgramContext,
		const uLang::SBuildContext& BuildContext) override;
	//~ End IIntraSemAnalysisInjection interface
};
