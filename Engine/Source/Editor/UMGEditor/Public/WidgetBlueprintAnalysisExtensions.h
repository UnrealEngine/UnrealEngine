// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "CoreTypes.h"
#include "Templates/Function.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"

class UClass;
class UWidgetBlueprint;
struct FViewModelWidgetConnections;
struct FWidgetConnectionEntry;
struct FWidgetPropertyOverrideEntry;

/**
 * How a module adds what it knows about a Widget Blueprint to the static analysis tools. The readers know UMG's own
 * mechanisms (class defaults, archetypes, variants, legacy property bindings, Blueprint graphs); a system that drives
 * widgets from outside them, such as view model bindings, reports its part through an extension.
 *
 * Register from StartupModule and keep the handle. Unregister in ShutdownModule: the registry calls back into the
 * registering module's code. Extensions run in registration order. Game thread only.
 */
namespace UE::WidgetAnalysis
{
	/** What one extension reports. Every member is optional. */
	struct FAnalysisExtension
	{
		/**
		 * Writes to widget properties that the extension drives, for TraceWidgetPropertyOverrides. Each entry sets WidgetName,
		 * PropertyName, Source, ApplicationStatus and SourceDetail; the tool assigns Order. PropertyNameFilter is an exact
		 * property name, or empty for every property.
		 */
		TFunction<void(const UWidgetBlueprint& WidgetBlueprint, FStringView PropertyNameFilter, TArray<FWidgetPropertyOverrideEntry>& OutOrigins)> ReadPropertyOrigins;

		/** (widget name, property name) pairs that the extension sets at runtime, so DescribeWidget doesn't resolve their static value. */
		TFunction<void(const UWidgetBlueprint& WidgetBlueprint, TSet<TPair<FName, FName>>& OutBoundProperties)> ReadBoundProperties;

		/**
		 * Connections the extension declares on the Widget Blueprint, for GetWidgetConnectionMap. Runs before the pass that
		 * lists the widget delegates nothing listens to, which skips every EventBinding and Delegate row already listed.
		 */
		TFunction<void(const UWidgetBlueprint& WidgetBlueprint, TArray<FWidgetConnectionEntry>& OutConnections)> ReadConnections;

		/**
		 * The Widget Blueprints that use SourceClass, each with its connections to it, for GetViewModelConnectionMap.
		 * Counts are left for the tool to fill. Returns false when SourceClass is not a class this extension reads.
		 */
		TFunction<bool(const UClass& SourceClass, TArray<FViewModelWidgetConnections>& OutWidgets)> MapSourceClassConnections;
	};

	/** Identifies a registered extension. */
	struct FAnalysisExtensionHandle
	{
		int32 Id = INDEX_NONE;

		bool IsValid() const
		{
			return Id != INDEX_NONE;
		}
	};

	UE_INTERNAL UMGEDITOR_API FAnalysisExtensionHandle RegisterAnalysisExtension(FAnalysisExtension Extension);

	/** No-op for an unset or already-removed handle. */
	UE_INTERNAL UMGEDITOR_API void UnregisterAnalysisExtension(FAnalysisExtensionHandle Handle);

	/** Every connection on WidgetBlueprint, the extensions' included, as GetWidgetConnectionMap lists them before filtering and sorting. */
	[[nodiscard]] UE_INTERNAL UMGEDITOR_API TArray<FWidgetConnectionEntry> MapConnections(const UWidgetBlueprint& WidgetBlueprint);

	namespace Private
	{
		/** Calls Visit on each registered extension, in registration order. */
		void ForEachAnalysisExtension(TFunctionRef<void(const FAnalysisExtension& Extension)> Visit);
	}
}
