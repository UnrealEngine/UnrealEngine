// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Kismet/KismetMathLibrary.h"
#include "TraitCore/Trait.h"
#include "TraitCore/TraitSharedData.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IUpdate.h"
#include "SteeringTrait.generated.h"

class UAnimSequence;

/**
 * Data needed to execute steering
 * 
 * Some steering data such as current anim asset / playback time is acquired via trait stack interfaces
 */
USTRUCT(meta = (DisplayName = "Steering"))
struct FSteeringTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// @TODO: This should belong in a parent class possibly? Discuss review, make JIRA
	// Current strength of the skeletal control
	UPROPERTY(EditAnywhere, Category = Alpha, meta = (PinShownByDefault))
	float Alpha = 1.0f;

	// The Orientation to steer towards
	UPROPERTY(EditAnywhere, Category=Evaluation, meta=(PinShownByDefault))
	FQuat TargetOrientation = FQuat::Identity;

	// @TODO Temp / try to remove this. Shouldn't have to feed as argument
	// Last root bone transform sampled
	UPROPERTY(EditAnywhere, Category = Evaluation, meta = (PinShownByDefault))
	FTransform RootBoneTransform = FTransform::Identity;

	UPROPERTY(EditAnywhere, Category=Filtering)
	bool bEnableTargetSmoothing = false;
	
	UPROPERTY(EditAnywhere, Category=Filtering)
	float SmoothTargetStiffness = 300;
	
	UPROPERTY(EditAnywhere, Category=Filtering)
	float SmoothTargetDamping = 1;
	
	// The number of seconds in the future before we should reach the TargetOrientation when play animations with no root motion rotation
	UPROPERTY(EditAnywhere, Category=Evaluation, meta=(PinShownByDefault))
	float ProceduralTargetTime = 0.2f;
	
	// The number of seconds in the future before we should reach the TargetOrientation when playing animations with root motion rotation
	UPROPERTY(EditAnywhere, Category=Evaluation, meta=(PinShownByDefault))
	float AnimatedTargetTime = 0.2f;

	// If less than this number of degrees of rotation is found over TargetTime seconds in the CurrentAnimAsset, then rotation will be added linearly to reach the TargetOrientation
	// Otherwise the root motion will be scaled to reach the TargetOrientation over TargetTime seconds
	UPROPERTY(EditAnywhere, DisplayName=RootMotionAngleThreshold, Category=Evaluation)
	float RootMotionThreshold = 1.0f;

	// below this movement speed (based on the root motion in the animation) disable steering
	UPROPERTY(EditAnywhere, Category=Evaluation)
	float DisableSteeringBelowSpeed = 1.0f;

	// Latent pin support boilerplate
	#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(Alpha) \
		GeneratorMacro(TargetOrientation) \
		GeneratorMacro(RootBoneTransform) \
		GeneratorMacro(bEnableTargetSmoothing) \
		GeneratorMacro(SmoothTargetStiffness) \
		GeneratorMacro(SmoothTargetDamping) \
		GeneratorMacro(ProceduralTargetTime) \
		GeneratorMacro(AnimatedTargetTime) \
		GeneratorMacro(RootMotionThreshold) \
		GeneratorMacro(DisableSteeringBelowSpeed) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FSteeringTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
	#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

/**
 * Add procedural delta to root motion to match target orientations
 * 
 * Ex: If your anim only rotates say 45 deg, but you need to warp it to 60 deg to match gameplay input
 */
namespace UE::AnimNext
{

struct FSteeringTrait : FAdditiveTrait, IUpdate, IEvaluate
{
	// @TODO: Hash we use use FNV1A32. Update macro to mention that and also comment if we still need it (?)
	DECLARE_ANIM_TRAIT(FSteeringTrait, 0x387fdf2a, FAdditiveTrait)

	using FSharedData = FSteeringTraitSharedData;

	// @TOOD: Memlayout this, after review, right now is organized to diff against old
	struct FInstanceData : FTrait::FInstanceData
	{
		/** Delta in seconds between updates, populated during PreUpdate */
		float DeltaTime = 0.f;

		/** Target orientation per instance */
		FQuat TargetOrientation = FQuat::Identity;

		/** Current Anim Asset, we look ahead to determine how much steering is needed, populated during PostEvaluate */
		TObjectPtr<const UAnimSequence> CurrentAnimAsset = nullptr;

		/** Current Anim Asset time, used with ProceduralTargetTime to get future root motion, populated during PostEvaluate  */
		float CurrentAnimAssetTime = 0;

		// @TODO: Currently not used, for reinits
		bool bResetFilter = true;

		/** Target after a smoothing spring has been applied */
		FQuat FilteredTarget = FQuat::Identity;
		
		/** Smoothing to apply to Target */
		FQuaternionSpringState TargetSmoothingState = FQuaternionSpringState();

		/** Last root bone transform sampled */
		FTransform RootBoneTransform = FTransform::Identity;
	};

	// IUpdate impl 
	virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

	// IEvaluate impl
	virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;
};

} // namespace UE::AnimNext

/** Task to run Steering on VM */
USTRUCT()
struct FAnimNextSteeringTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextSteeringTask)

	static FAnimNextSteeringTask Make(UE::AnimNext::FSteeringTrait::FInstanceData* InstanceData, const UE::AnimNext::FSteeringTrait::FSharedData* SharedData);

	// Task entry point
	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

	UE::AnimNext::FSteeringTrait::FInstanceData* InstanceData = nullptr;
	const UE::AnimNext::FSteeringTrait::FSharedData* SharedData = nullptr;
};