// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TraitCore/Trait.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IHierarchy.h"
#include "TraitInterfaces/ITimeline.h"
#include "TraitInterfaces/IUpdate.h"

#include "EasingModifierTrait.generated.h"

/** A trait that blends a source input towards a target, supporting Verse easing_modifier(skeleton)  */
USTRUCT(meta = (Hidden, DisplayName = "UAF easing_modifier(skeleton)", ShowTooltip=true))
struct FEasingModifierTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	/** First output to be blended (BlendWeight is 0.0). */
	UPROPERTY()
	FAnimNextTraitHandle Source;

	/** Second output to be blended (BlendWeight is 1.0). */
	UPROPERTY()
	FAnimNextTraitHandle Target;

	/** How much to blend our two children: 0.0 is fully Source while 1.0 is fully Target. */
	UPROPERTY(EditAnywhere, Category = "Layer")
	float BlendWeight = 0.0f;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(Source) \
		GeneratorMacro(Target) \
		GeneratorMacro(BlendWeight) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FEasingModifierTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::UAF
{
	/**
	 * FEasingModifierTrait
	 * 
	 * A trait that blends a source input towards a target, supporting Verse easing_modifier(skeleton)
	 */
	struct FEasingModifierTrait : FBaseTrait, IUpdate, IEvaluate, IUpdateTraversal, IHierarchy, ITimeline
	{
		DECLARE_ANIM_TRAIT(FEasingModifierTrait, FBaseTrait)

		using FSharedData = FEasingModifierTraitSharedData;

		struct FInstanceData : FTrait::FInstanceData
		{
			FTraitPtr Source;
			FTraitPtr Target;

			// Cached blend weight 
			float BlendWeight = 0.0f;

			// Cached relevancy flags
			uint8 bRelevantSource : 1 = false;
			uint8 bRelevantTarget : 1  = false;
			uint8 bNewlyRelevantTarget : 1  = false;

			void Construct(const FExecutionContext& Context, const FTraitBinding& Binding);
		};

		// IEvaluate impl
		virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

		// IUpdate impl
		virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

		// IUpdateTraversal impl
		virtual void QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const override;

		// IHierarchy impl
		virtual uint32 GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const override;
		virtual void GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const override;

		// ITimeline impl
		virtual void GetSyncMarkers(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineSyncMarkerArray& OutSyncMarkers) const override;
		virtual bool GetState(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineState& OutTimelineState) const override;
		virtual bool GetDelta(const FExecutionContext& Context, const TTraitBinding<ITimeline>& Binding, FTimelineDelta& OutTimelineDelta) const override;
	};
}
