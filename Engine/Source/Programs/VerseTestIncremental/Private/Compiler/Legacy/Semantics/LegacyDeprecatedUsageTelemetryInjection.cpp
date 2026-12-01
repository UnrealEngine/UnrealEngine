// Copyright Epic Games, Inc. All Rights Reserved.

#include "Compiler/Legacy/Semantics/DeprecatedUsageTelemetryInjection.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/DeprecatedAttributeUtils.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"

namespace VerseLegacy
{

void CDeprecatedUsageTelemetryInjection::RecordIfRelevant(
	const CSemanticProgram& Program,
	const SBuildParams& BuildParams,
	const CAstPackage& Package,
	const CDefinition& Definition,
	CDiagnostics& Diagnostics) const
{
	// Shared resolution and identity, so this path, the serialized-asset detection and the compile
	// diagnostic agree on the marker and the key. Split against the current release, which is the
	// release the telemetry measures against.
	const EDeprecatedUsageStatus Status = ClassifyDeprecatedUsage(
		ResolveDeprecatedUsage(Definition, Program), BuildParams._CurrentFNVersion);
	if (Status == EDeprecatedUsageStatus::None)
	{
		return;
	}

	CUTF8String QualifiedName = MakeQualifiedNameForUsageTelemetry(Definition);
	if (Status == EDeprecatedUsageStatus::Discontinued)
	{
		Diagnostics.AppendUseOfDiscontinuedDefinition(Move(QualifiedName), Package._Name);
	}
	else
	{
		Diagnostics.AppendUseOfDeprecatedDefinition(Move(QualifiedName), Package._Name);
	}
}

} // namespace uLang
