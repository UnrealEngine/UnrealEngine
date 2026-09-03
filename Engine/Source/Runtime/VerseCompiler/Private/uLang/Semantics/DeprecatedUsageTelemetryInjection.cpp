// Copyright Epic Games, Inc. All Rights Reserved.

#include "uLang/Semantics/DeprecatedUsageTelemetryInjection.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/CompilerPasses/CompilerTypes.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/DeprecatedAttributeUtils.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticScope.h"

namespace uLang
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
