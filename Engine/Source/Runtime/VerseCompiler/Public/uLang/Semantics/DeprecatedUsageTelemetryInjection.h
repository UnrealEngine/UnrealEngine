// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Common.h"
#include "uLang/Semantics/DefinitionUsageTelemetryInjection.h"

namespace uLang
{
	/// Records uses of @deprecated definitions in user packages, routing each use to the
	/// "deprecated" or "discontinued" bucket based on the package's _UploadedAtFNVersion vs.
	/// the @deprecated{DiscontinuedAtFNVersion := N} cutoff. Registered only in publish-context
	/// cooks (gated by ESolIdeFlags::WithDefinitionUsageTelemetry in Solaris) and by the verse
	/// test runner.
	class AUTORTFM_DISABLE CDeprecatedUsageTelemetryInjection final : public CDefinitionUsageTelemetryInjection
	{
	protected:
		VERSECOMPILER_API virtual void RecordIfRelevant(
			const CSemanticProgram& Program,
			const CAstPackage& Package,
			const CDefinition& Definition,
			CDiagnostics& Diagnostics) const override;
	};
}
