// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "Compiler/Legacy/VerseLegacyPrelude.h"

#include "AutoRTFM/Defines.h"
#include "uLang/Common/Common.h"
#include "Compiler/Legacy/Semantics/DefinitionUsageTelemetryInjection.h"

namespace VerseLegacy
{
	/// Records uses of @deprecated definitions in user packages, bucketing each as "deprecated" or
	/// "discontinued" by the build's _CurrentFNVersion against the DiscontinuedAtFNVersion cutoff.
	/// Registered in publish-context cooks (ESolIdeFlags::WithDefinitionUsageTelemetry) and by the
	/// verse test runner.
	class AUTORTFM_DISABLE CDeprecatedUsageTelemetryInjection final : public CDefinitionUsageTelemetryInjection
	{
	protected:
		virtual void RecordIfRelevant(
			const CSemanticProgram& Program,
			const SBuildParams& BuildParams,
			const CAstPackage& Package,
			const CDefinition& Definition,
			CDiagnostics& Diagnostics) const override;
	};
}
