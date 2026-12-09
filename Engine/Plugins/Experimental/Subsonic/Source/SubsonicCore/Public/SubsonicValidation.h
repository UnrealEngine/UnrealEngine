// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

#define UE_API SUBSONICCORE_API

namespace UE::Subsonic::Core
{
	// Forward Declarations
	struct FSubsonicEventCollectionDefinition;

#if WITH_EDITOR
	/**
	 * One validation pass, two consumers. ValidateDefinition walks a collection and appends
	 * findings; USubsonicEventCollection::IsDataValid runs it with inheritance checks and routes
	 * Error and Warning findings into the asset-validation context (only Error fails the check),
	 * and the collection editor runs it to build per-row diagnostics.
	 *
	 * The whole pass is editor-only. Nothing validates at runtime, so a configuration error that
	 * raises an editor warning is silent in a packaged build.
	 *
	 * Producers are the pass's own empty-event-name check, its check for a collection's Private
	 * parameter that an inherited Public one of its name replaces (a binding to it plays the Public one,
	 * as FindBindingSource names it, so its value has no effect; an event's own parameter is never
	 * replaced), its check for a binding whose path no longer resolves or that no parameter can drive,
	 * such as one that removing a parent leaves, its checks of each action's names (see
	 * SubsonicDataStoreHandle.h) and of the namespace events share with collection parameters, each
	 * action's IsDataValid override, and the inheritance-signature checks. The pass hands each override
	 * the definition under validation, so an action can check what it names elsewhere in the collection,
	 * such as the event a Delay Event executes. An action override need not know its row context: the
	 * pass stamps the owning event name and action index onto findings that left them unset, and only
	 * where unset, so an override may deliberately attribute a finding elsewhere.
	 *
	 * Two filtering rules mean absence of a row diagnostic does not imply validity: Info findings
	 * are discarded, and a Warning or Error the pass could not attribute to a specific event and
	 * action raises the collection-level indicator without landing on any row.
	 */
	namespace Validation
	{
		enum class ESeverity : uint8
		{
			Info,
			Warning,
			Error
		};

		// A single finding. Defaults to Warning so a producer that omits a severity over-reports
		// rather than passing silently.
		struct FSubsonicDataValidationContext
		{
			ESeverity Severity = ESeverity::Warning;

			FText Message;

			// Names what emitted the finding, so consumers can filter by origin instead of matching
			// message text.
			FName ProducerId;

			// Location of the finding. A producer may leave any of these unset; ValidateDefinition
			// stamps the owning event name and action index onto findings that did not set them.
			FName EventName;
			FName ParameterName;
			int32 ActionIndex = INDEX_NONE;
		};

		// Producer of the findings for an event that shares its name with a collection parameter.
		UE_INTERNAL extern UE_API const FName NamespaceProducerId;

		// Producer of the findings for an action's handle member: unset, or naming an entry of another type.
		UE_INTERNAL extern UE_API const FName AudioHandleProducerId;

		// Producer of the findings for a binding whose path no longer resolves or that no parameter can drive.
		UE_INTERNAL extern UE_API const FName StaleBindingProducerId;

		struct FPassContext
		{
			// Also run the inheritance-signature checks, which resolve the definition's ancestors.
			bool bCheckInheritance = false;
		};

		// Appends findings for the given definition: the empty-event-name check, a warning for each
		// Private parameter of the collection that an inherited Public one of its name replaces,
		// a warning for each binding whose path no longer resolves or that no parameter can drive, the
		// name checks of each action, each action's IsDataValid override, the namespace checks, and
		// (when requested) the inheritance-signature checks. Actions of local events only; inherited ones
		// are validated by the collection that authors them. Does not clear OutValidationContext.
		UE_API void ValidateDefinition(const FSubsonicEventCollectionDefinition& Definition, const FPassContext& Context, TArray<FSubsonicDataValidationContext>& OutValidationContext);
	} // namespace Validation
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core
#undef UE_API // SUBSONICCORE_API
