// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/// How a use of a definition counts as deprecated.
	enum class EDeprecatedUsageStatus : uint8_t
	{
		None,         ///< Not deprecated, directly or via any enclosing container.
		Deprecated,   ///< Deprecated, still available at the comparison version.
		Discontinued, ///< Cutoff at or below the comparison version.
	};

	/// The @deprecated marker governing a use of a definition.
	struct SDeprecatedUsage
	{
		/// The definition carrying the governing @deprecated. Null when the use is not deprecated.
		const CDefinition* _Source = nullptr;

		/// The cutoff read of that same attribute.
		TOptional<uint64_t> _DiscontinuedAtFNVersion;

		bool IsDeprecated() const { return _Source != nullptr; }
	};

	/// Resolves the @deprecated marker governing a use of Definition, following propagation from
	/// enclosing containers. The earliest DiscontinuedAtFNVersion wins, since a member is unusable as
	/// soon as any container around it is discontinued - the rule @available combines with in
	/// CalculateCombinedAvailableAttributeVersion.
	VERSECOMPILER_API SDeprecatedUsage ResolveDeprecatedUsage(
		const CDefinition& Definition,
		const CSemanticProgram& Program);

	/// Splits a resolved use into deprecated vs discontinued at ComparisonFNVersion, so callers choose
	/// which release to judge the use against.
	VERSECOMPILER_API EDeprecatedUsageStatus ClassifyDeprecatedUsage(
		const SDeprecatedUsage& Usage,
		uint64_t ComparisonFNVersion);

	/// The canonical telemetry identity for a definition: "<enclosing scope path>/<name>", e.g.
	/// "/Verse.org/MyModule/my_type". Every @deprecated/@discontinued usage-telemetry path (Verse-source
	/// diagnostics and serialized-asset detection) uses this one helper so the same API always maps to
	/// the same key. Do not use UObject::GetVersePath() instead: it rebuilds from the dash-mangled cooked
	/// object name and drops the module segments of any definition not declared directly at the package
	/// root.
	VERSECOMPILER_API CUTF8String MakeQualifiedNameForUsageTelemetry(const CDefinition& Definition);
}
