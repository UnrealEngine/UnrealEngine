// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "TraitCore/Trait.h"
#include "TraitInterfaces/IDiscreteBlend.h"
#include "TraitInterfaces/IGarbageCollection.h"
#include "TraitInterfaces/IUpdate.h"
#include "Graph/AnimNextAnimationGraph.h"
#include "Graph/AnimNextAnimGraph.h"
#include "Graph/AnimNextGraphInstance.h"
#include "TraitInterfaces/IBlendStack.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IHierarchy.h"
#include "Animation/AnimSequence.h"

#include "MontageTrait.generated.h"


/** A trait that can play a montage based on the provided slot name */
USTRUCT(meta = (DisplayName = "Montage Trait", ShowTooltip=true))
struct FUAFMontageTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	UPROPERTY()
	FAnimNextTraitHandle Source;

	/** The name of this slot **/
	UPROPERTY(EditAnywhere, Category = "Montage")
	FName SlotName;

	/** If true it will always update the source input, even when montages are fully blended in **/
	UPROPERTY(EditAnywhere, Category = "Montage")
	bool bAlwaysUpdateSource = false;

	// Latent pin support boilerplate
#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(SlotName) \
		GeneratorMacro(bAlwaysUpdateSource)

GENERATE_TRAIT_LATENT_PROPERTIES(FUAFMontageTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR

};

namespace UE::UAF
{
	struct FMontageTrait : FBaseTrait, IUpdate, IEvaluate, IHierarchy, IUpdateTraversal
	{
		DECLARE_ANIM_TRAIT(FMontageTrait, FBaseTrait)

		struct FMontageEvalTaskData
		{
			float AnimPosition = 0.0f;
			TWeakObjectPtr<UAnimSequence> WeakAnimationSequence = nullptr;

			FMontageEvalTaskData(float InAnimPosition, UAnimSequence* InAnimSequence)
				: AnimPosition(InAnimPosition)
				, WeakAnimationSequence(InAnimSequence)
			{ }
		};

		struct FInstanceData : FTrait::FInstanceData
		{
			/** Input node from which we receive the source pose to blend montages against during blend windows */
			FTraitPtr Source;

			/** The current blend weight of the source input */
			float SourceWeight = 1.0f;

			/** The source weight of the previous update, used to calculate if the source is blending out */
			float LastUpdateSourceWeight = 0.0f;

			/** Delta in seconds between updates, populated during PreUpdate */
			float DeltaTime = 0.f;

			/** The individual weights for each montage animation, plus source if relevant */
			TArray<float> PoseWeights;

			/** The anim data needed for the evaluation task for this slot */
			TArray<FMontageEvalTaskData> EvalTaskDataForSlot;

			void Construct(const FExecutionContext& Context, const FTraitBinding& Binding);
		};

		using FSharedData = FUAFMontageTraitSharedData;

		// IUpdate impl
		virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

		// IEvaluate impl
		virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

		// IHierarchy impl
		virtual uint32 GetNumChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding) const override;
		virtual void GetChildren(const FExecutionContext& Context, const TTraitBinding<IHierarchy>& Binding, FChildrenArray& Children) const override;

		// IUpdateTraversal impl
		virtual void QueueChildrenForTraversal(FUpdateTraversalContext& Context, const TTraitBinding<IUpdateTraversal>& Binding, const FTraitUpdateState& TraitState, FUpdateTraversalQueue& TraversalQueue) const override;
	};
}
