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
	// Mirror the analyzer's ValidateDefinitionUseOrOverride: walk to the accessibility
	// root (so parametric instantiations don't trip the GetAttributes ensure), then use
	// GetDeprecatedSource so uses of definitions that live inside a @deprecated container
	// are recorded the same way the analyzer warns about them. Reading IsDeprecated
	// directly would miss propagation cases (member of a @deprecated module/class/etc.).
	const CDefinition& AttrRoot = Definition.GetDefinitionAccessibilityRoot();
	const CDefinition* DeprecatedSource = AttrRoot.GetDeprecatedSource();
	if (!DeprecatedSource)
	{
		return;
	}

	CUTF8String QualifiedName(
		"%s/%s",
		Definition._EnclosingScope.GetScopePath('/', CScope::EPathMode::PrefixSeparator).AsCString(),
		Definition.AsNameCString());

	// Payload (DiscontinuedAtFNVersion, Message) lives on whichever definition actually
	// carries the @deprecated attribute - that's the leaf when it's directly marked, the
	// enclosing container otherwise. Same source the analyzer reads when constructing the
	// warning text, so the telemetry routing matches the warning routing.
	const TOptional<uint64_t> CutoffVersion = GetDeprecatedAttributeDiscontinuedAtFNVersion(DeprecatedSource->GetAttributes(), Program);
	const bool bIsAtOrAboveCutoff = CutoffVersion.IsSet()
		&& static_cast<uint64_t>(Package._UploadedAtFNVersion) >= CutoffVersion.GetValue();
	if (bIsAtOrAboveCutoff)
	{
		Diagnostics.AppendUseOfDiscontinuedDefinition(Move(QualifiedName));
	}
	else
	{
		Diagnostics.AppendUseOfDeprecatedDefinition(Move(QualifiedName));
	}
}

} // namespace uLang
