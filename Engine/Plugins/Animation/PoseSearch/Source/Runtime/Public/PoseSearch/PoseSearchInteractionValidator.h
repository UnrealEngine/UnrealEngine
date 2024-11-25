// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Animation/AnimTypes.h"

namespace UE::PoseSearch
{
#if ENABLE_ANIM_DEBUG
struct FInteractionIsland;

// Experimental, this feature might be removed without warning, not for production use
struct FInteractionValidator
{
	enum class EPhase
	{
		MotionMatchingInteractionUpdate,
		MotionMatchingInteractionEvaluate,
		HistoryCollectorUpdate,
		HistoryCollectorEvaluate
	};

	FInteractionValidator(UObject* AnimContext, EPhase Phase);
	~FInteractionValidator();

	const UObject* ValidatingAnimContext = nullptr;
	FInteractionIsland* ValidatingIsland = nullptr;
};

#define CheckInteractionThreadSafety(AnimContext, Phase) FInteractionValidator(AnimContext, Phase)
#else
#define CheckInteractionThreadSafety(AnimContext, Phase)
#endif // ENABLE_ANIM_DEBUG

} // namespace UE::PoseSearch