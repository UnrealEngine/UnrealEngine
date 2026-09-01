// Copyright Epic Games, Inc. All Rights Reserved.

#include "uLang/Semantics/DeprecatedUsageTelemetryInjection.h"

#include "uLang/Common/Text/UTF8String.h"
#include "uLang/Diagnostics/Diagnostics.h"
#include "uLang/Semantics/Definition.h"
#include "uLang/Semantics/DeprecatedAttributeUtils.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Semantics/SemanticScope.h"

namespace uLang
{

void CDeprecatedUsageTelemetryInjection::RecordIfRelevant(
	const CSemanticProgram& Program,
	const CAstPackage& Package,
	const CDefinition& Definition,
	CDiagnostics& Diagnostics) const
{
	// Shared propagation-aware classification and identity, so this Verse-source path and the
	// serialized-asset detection always agree on both the split and the key for the same API.
	const EDeprecatedUsageStatus Status = ClassifyDeprecatedUsageForTelemetry(
		Definition, Program, static_cast<uint64_t>(Package._UploadedAtFNVersion));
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
