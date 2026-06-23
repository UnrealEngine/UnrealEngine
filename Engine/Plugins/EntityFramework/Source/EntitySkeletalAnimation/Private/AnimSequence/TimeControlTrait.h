// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TraitCore/Trait.h"
#include "TraitInterfaces/ITimeline.h"
#include "TraitInterfaces/IUpdate.h"

#include "TimeControlTrait.generated.h"

/** A trait that is used to control the timeline of an anim sequence being played back in Verse */
USTRUCT(meta = (Hidden, DisplayName = "UAF skeletal_animation time control", ShowTooltip=true))
struct FTimeControlTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	/** The last-requested time */
	UPROPERTY(EditAnywhere, Category = "Time Control")
	float CurrentTimeRequest = 0.0f;

	/** Generational counter used to handle multiple set current time requests */
	UPROPERTY(EditAnywhere, Category = "Time Control")
	uint32 CurrentTimeRequestCounter = MAX_uint32;

	/** Whether we are playing/paused */
	UPROPERTY(EditAnywhere, Category = "Time Control")
	bool bPlaying = false;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(CurrentTimeRequest) \
		GeneratorMacro(CurrentTimeRequestCounter) \
		GeneratorMacro(bPlaying) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FTimeControlTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::UAF
{
	/**
	 * FTimeControlTrait
	 * 
	 * A trait that is used to control the timeline of an anim sequence being played back in Verse
	 */
	struct FTimeControlTrait : FAdditiveTrait, IUpdate, ITimeline
	{
		DECLARE_ANIM_TRAIT(FTimeControlTrait, FAdditiveTrait)

		using FSharedData = FTimeControlTraitSharedData;

		struct FInstanceData : FTrait::FInstanceData
		{
			uint32 ProcessedCurrentTimeRequest = MAX_uint32;
		};

		// IUpdate impl
		virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const;
		
		// ITimeline impl
		virtual bool GetState(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineState& OutTimelineState) const override;
	};
}
