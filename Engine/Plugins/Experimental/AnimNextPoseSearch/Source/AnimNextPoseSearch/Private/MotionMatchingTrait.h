// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "TraitCore/Trait.h"
#include "TraitCore/TraitSharedData.h"
#include "TraitInterfaces/IUpdate.h"
#include "MotionMatchingTrait.generated.h"

USTRUCT(meta = (DisplayName = "Motion Matching"))
struct FMotionMatchingTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// Asset to use as a sub-graph
	UPROPERTY(EditAnywhere, Category = "Default")
	TObjectPtr<const UAnimNextAnimationGraph> AnimationGraph;

	// Entry point in the Subgraph that we will use
	UPROPERTY(EditAnywhere, Category = "Default", meta=(CustomWidget = "ParamName", AllowedParamType = "FAnimNextEntryPoint"))
	FName EntryPoint;

	// @todo: support array of databases
	// database to search from
	UPROPERTY(EditAnywhere, Category = "Default")
	TObjectPtr<const UObject> Database;

	UPROPERTY(EditAnywhere, Category = "Default")
	FAlphaBlendArgs BlendArguments;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(AnimationGraph) \
		GeneratorMacro(EntryPoint) \
		GeneratorMacro(Database) \
		GeneratorMacro(BlendArguments) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FMotionMatchingTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::AnimNext
{

struct FMotionMatchingTrait : FAdditiveTrait, IUpdate
{
	DECLARE_ANIM_TRAIT(FMotionMatchingTrait, 0xf1572ff4, FAdditiveTrait)

	using FSharedData = FMotionMatchingTraitSharedData;
		
	struct FInstanceData : FTrait::FInstanceData
	{
	};

	// IUpdate impl
	virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;
};

} // namespace UE::AnimNext
