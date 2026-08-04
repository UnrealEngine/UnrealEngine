// Copyright Epic Games, Inc. All Rights Reserved.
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

		struct FPassContext
		{
			// Also run the inheritance-signature checks, which resolve the definition's ancestors.
			bool bCheckInheritance = false;
		};

		// Appends findings for the given definition: the empty-event-name check, each action's
		// IsDataValid override, and (when requested) the inheritance-signature checks. Local events
		// only; inherited entries are validated by the collection that authors them. Does not clear
		// OutValidationContext.
		UE_API void ValidateDefinition(const FSubsonicEventCollectionDefinition& Definition, const FPassContext& Context, TArray<FSubsonicDataValidationContext>& OutValidationContext);
	} // namespace Validation
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core
#undef UE_API // SUBSONICCORE_API
