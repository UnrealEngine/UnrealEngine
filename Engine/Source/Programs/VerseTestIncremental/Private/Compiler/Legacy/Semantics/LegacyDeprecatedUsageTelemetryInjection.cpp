// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Compiler/Legacy/Semantics/DeprecatedUsageTelemetryInjection.h"
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "uLang/Common/Text/UTF8String.h"
#include "Compiler/Legacy/CompilerPasses/CompilerTypes.h"
#include "Compiler/Legacy/Diagnostics/Diagnostics.h"
#include "Compiler/Legacy/Semantics/Definition.h"
#include "Compiler/Legacy/Semantics/DeprecatedAttributeUtils.h"
#include "Compiler/Legacy/Semantics/Expression.h"
#include "Compiler/Legacy/Semantics/SemanticProgram.h"
#include "Compiler/Legacy/Semantics/SemanticScope.h"
#include "Compiler/Legacy/SourceProject/VerseScope.h"

namespace VerseLegacy
{

namespace
{

/// The package that declares Definition. A module is reached through its own package reference, which is
/// the first part's package and which the built-in modules lack, so those fall back to their parts.
const CAstPackage* GetDefiningPackage(const CDefinition& Definition)
{
	if (const CModule* Module = Definition.AsNullable<CModule>())
	{
		if (const CAstPackage* Package = Module->GetIrPackage())
		{
			return Package;
		}
		for (const CModulePart* Part : Module->GetParts())
		{
			if (const CAstPackage* Package = Part->GetIrPackage())
			{
				return Package;
			}
		}
		return nullptr;
	}
	return Definition._EnclosingScope.GetPackage();
}

} // namespace

void CDeprecatedUsageTelemetryInjection::RecordIfRelevant(
	const CSemanticProgram& Program,
	const SBuildParams& BuildParams,
	const CAstPackage& Package,
	const CDefinition& Definition,
	CDiagnostics& Diagnostics) const
{
	// The accessibility root is the definition a reference ultimately names: the prototype of a
	// parametric instantiation, the base of an override.
	const CDefinition& Root = Definition.GetDefinitionAccessibilityRoot();
	const CAstPackage* DefiningPackage = GetDefiningPackage(Root);
	if (!DefiningPackage || !IsAPIScope(DefiningPackage->_VerseScope))
	{
		return;
	}

	// Shared resolution and identity, so this path, the serialized-asset detection and the compile
	// diagnostic agree on the marker and the key. Split against the current release, which is the
	// release the telemetry measures against.
	const EDeprecatedUsageStatus Status = ClassifyDeprecatedUsage(
		ResolveDeprecatedUsage(Root, Program), BuildParams._CurrentFNVersion);
	if (Status == EDeprecatedUsageStatus::None)
	{
		return;
	}

	CUTF8String QualifiedName = MakeQualifiedNameForUsageTelemetry(Root);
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
