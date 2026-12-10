// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Semantics/DefinitionUsageTelemetryInjection.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/DefinitionReferenceVisitor.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"

namespace VerseLegacy
{

bool CDefinitionUsageTelemetryInjection::Ingest(
	const SIntraSemInjectArgs& Args,
	const SProgramContext& ProgramContext,
	const SBuildContext& BuildContext)
{
	// Run after SemanticPass_Code: function-body identifiers are resolved to
	// Identifier_Function/Identifier_Data during Deferred_OpenFunctionBodyExpressions,
	// which happens in the Code pass. At Attributes time they're still Identifier_Unresolved
	// and the walker would skip them.
	if (Args._InjectionPass != ESemanticPass::SemanticPass_Code)
	{
		return false;
	}
	if (BuildContext._Diagnostics->HasErrors())
	{
		return false;
	}

	const CSemanticProgram& Program = *Args._Program;
	const SBuildParams& BuildParams = BuildContext._Params;
	CDiagnostics& Diagnostics = *BuildContext._Diagnostics;
	ForEachDefinitionReferenceInUserPackages(Program,
		[this, &Program, &BuildParams, &Diagnostics](const CAstPackage& Package, const CDefinition& Definition)
		{
			RecordIfRelevant(Program, BuildParams, Package, Definition, Diagnostics);
		});

	return false;
}

} // namespace uLang
