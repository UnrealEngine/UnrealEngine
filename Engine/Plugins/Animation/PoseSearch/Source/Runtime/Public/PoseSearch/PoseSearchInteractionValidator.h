// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimTypes.h"

namespace UE::PoseSearch
{
#if ENABLE_ANIM_DEBUG
struct FInteractionIsland;

// Experimental, this feature might be removed without warning, not for production use
struct POSESEARCH_API FInteractionValidator
{
	explicit FInteractionValidator(const UObject* AnimContext);
	explicit FInteractionValidator(FInteractionIsland* InValidatingIsland);
	~FInteractionValidator();

	const UObject* ValidatingAnimContext = nullptr;
	FInteractionIsland* ValidatingIsland = nullptr;
};

#define CheckInteractionThreadSafety(ValidationContext) const FInteractionValidator InteractionValidator(ValidationContext)
#else
#define CheckInteractionThreadSafety(ValidationContext)
#endif // ENABLE_ANIM_DEBUG

} // namespace UE::PoseSearch