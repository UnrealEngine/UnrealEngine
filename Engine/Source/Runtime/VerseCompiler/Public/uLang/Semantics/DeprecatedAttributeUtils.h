// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "uLang/Common/Common.h"
#include "uLang/Common/Misc/Optional.h"
#include "uLang/Common/Text/UTF8String.h"
#include <cstdint>

namespace uLang
{
	class CAttributable;
	class CDefinition;
	class CSemanticProgram;

	/// Read the cutoff version off an @deprecated{DiscontinuedAtFNVersion := X} attribute.
	/// Returns empty if the attribute is missing the DiscontinuedAtFNVersion field or it isn't
	/// a parseable integer literal.
	VERSECOMPILER_API TOptional<uint64_t> GetDeprecatedAttributeDiscontinuedAtFNVersion(
		const CAttributable& Attributable,
		const CSemanticProgram& Program);

	/// How a definition counts toward the @deprecated/@discontinued usage telemetry.
	enum class EDeprecatedUsageStatus : uint8_t
	{
		None,         ///< Not deprecated, directly or via any enclosing container.
		Deprecated,   ///< Deprecated but still available at the given UploadedAtFNVersion.
		Discontinued, ///< Deprecated with a DiscontinuedAtFNVersion cutoff at or below the given UploadedAtFNVersion.
	};

	/// The single classification used by every @deprecated/@discontinued usage-telemetry path.
	/// Propagation-aware: resolves GetDeprecatedSource() via the accessibility root, so a definition
	/// deprecated only through an enclosing @deprecated container classifies like one marked directly
	/// (plain IsDeprecated() would miss those). The deprecated-vs-discontinued split compares the
	/// attribute's DiscontinuedAtFNVersion cutoff against UploadedAtFNVersion.
	VERSECOMPILER_API EDeprecatedUsageStatus ClassifyDeprecatedUsageForTelemetry(
		const CDefinition& Definition,
		const CSemanticProgram& Program,
		uint64_t UploadedAtFNVersion);

	/// The canonical telemetry identity for a definition: "<enclosing scope path>/<name>", e.g.
	/// "/Verse.org/MyModule/my_type". Every @deprecated/@discontinued usage-telemetry path (Verse-source
	/// diagnostics and serialized-asset detection) uses this one helper so the same API always maps to
	/// the same key. Do not use UObject::GetVersePath() instead: it rebuilds from the dash-mangled cooked
	/// object name and drops the module segments of any definition not declared directly at the package
	/// root.
	VERSECOMPILER_API CUTF8String MakeQualifiedNameForUsageTelemetry(const CDefinition& Definition);
}
