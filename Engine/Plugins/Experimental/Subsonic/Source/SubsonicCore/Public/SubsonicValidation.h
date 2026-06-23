// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "GameplayTagContainer.h"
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

		struct FSubsonicDataValidationContext
		{
			ESeverity Severity = ESeverity::Warning;
			FText Message;
			FName ProducerId;
			FGameplayTag EventTag;
			FName ParameterName;
			int32 ActionIndex = INDEX_NONE;
		};

		struct FPassContext
		{
			bool bCheckInheritance = false;
		};

		UE_API void ValidateDefinition(const FSubsonicEventCollectionDefinition& Definition, const FPassContext& Context, TArray<FSubsonicDataValidationContext>& OutValidationContext);
	} // namespace Validation
#endif // WITH_EDITOR
} // namespace UE::Subsonic::Core
#undef UE_API // SUBSONICCORE_API
