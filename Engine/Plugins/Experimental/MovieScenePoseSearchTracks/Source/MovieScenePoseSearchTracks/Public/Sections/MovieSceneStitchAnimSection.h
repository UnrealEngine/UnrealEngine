// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "MovieSceneSection.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "EntitySystem/IMovieSceneEntityProvider.h"
#include "StructUtils/InstancedStruct.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "Animation/AnimationAsset.h"
#include "EvaluationVM/EvaluationTask.h"
#include "AnimSequencerInstanceProxy.h"
#include "MovieSceneStitchAnimSection.generated.h"

USTRUCT()
struct FMovieSceneStitchAnimComponentData
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UObject> StitchDatabase;

	UPROPERTY()
	TObjectPtr<UAnimationAsset> TargetPoseAsset;
	
	UPROPERTY()
	float TargetAnimationTimeSeconds = 0.0f;

	UPROPERTY()
	FTransform TargetTransform;

	UPROPERTY()
	FFrameNumber StartFrame;

	UPROPERTY()
	FFrameNumber EndFrame;

	UPROPERTY()
	ESwapRootBone SwapRootBone = ESwapRootBone::SwapRootBone_None;

	double MapTimeToSectionSeconds(FFrameTime InPosition, FFrameRate InFrameRate) const;
};

USTRUCT()
struct FMovieSceneStitchAnimEvaluationTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FMovieSceneStitchAnimEvaluationTask)

	// Task entry point
	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

	UPROPERTY()
	FMovieSceneStitchAnimComponentData StitchData;

	// Initial sequencer time when the motion matching calculation was done
	UPROPERTY()
	float InitialTime = -1.0f;

	// Time until our target pose
	UPROPERTY()
	float TimeToTarget = -1.0f;

	// Previous sequencer time
	UPROPERTY()
	float PreviousTime = -1.0f;

	// Current sequencer time
	UPROPERTY()
	float CurrentTime = -1.0f;

	UPROPERTY()
	FTransform InitialRootTransform;

	UPROPERTY()
	TWeakObjectPtr<const UObject> ContextObject;

	UPROPERTY()
	FTransform SequenceTransformOrigin;

	// Calculated and cached by the motion match at InitialTime
	UPROPERTY()
	mutable TObjectPtr<UAnimationAsset> MatchedAsset;

	UPROPERTY()
	mutable float MatchedAssetTime = 0.f;

	UPROPERTY()
	mutable float MatchedAssetPlayRate = 1.0f;

	UPROPERTY()
	TOptional<FQuat> InverseMeshToActorRotation;
};


/**
 * Handles generating and playing back transitional skeletal animations from a stitch database.
 */
UCLASS( MinimalAPI )
class UMovieSceneStitchAnimSection
	: public UMovieSceneSection
	, public IMovieSceneEntityProvider
{
	GENERATED_BODY()

public:

	UMovieSceneStitchAnimSection(const FObjectInitializer& ObjectInitializer);

	UPROPERTY(EditAnywhere, Category = "Stitch", meta=(AllowedClasses = "/Script/PoseSearch.PoseSearchDatabase"))
	TObjectPtr<UObject> StitchDatabase;

	UPROPERTY(EditAnywhere, Category = "Stitch")
	TObjectPtr<UAnimationAsset> TargetPoseAsset;

	// TODO: Is this the best way to specify this?
	UPROPERTY(EditAnywhere, Category = "Stitch")
	float TargetAnimationTimeSeconds = 0.0f;

	UPROPERTY(EditAnywhere, Category = "Stitch")
	FTransform TargetTransform;

	// TODO: Would be nice to standardize these properties across multiple anim tracks
	UPROPERTY(EditAnywhere, Category = "Root Motion")
	bool bBlendFirstChildOfRoot = false;
	
	UPROPERTY(EditAnywhere, Category = "Root Motion")
	int32 ChildBoneIndex = INDEX_NONE;

	UPROPERTY(EditAnywhere, Category = "Root Motion")
	ESwapRootBone SwapRootBone = ESwapRootBone::SwapRootBone_Actor;

	UPROPERTY(EditAnywhere, Category = "Mixed Animation")
	TInstancedStruct<FMovieSceneMixedAnimationTarget> MixedAnimationTarget;

	UPROPERTY(EditAnywhere, Category = "Mixed Animation")
	int32 MixedAnimationPriority = 0;

	/** The weight curve for this animation section */
	UPROPERTY()
	FMovieSceneFloatChannel Weight;

	//~ UMovieSceneSection interface
	virtual EMovieSceneChannelProxyType CacheChannelProxy() override;
	virtual UObject* GetSourceObject() const override;

protected:

	virtual float GetTotalWeightValue(FFrameTime InTime) const override;

	/** ~IMovieSceneEntityProvider interface */
	virtual void ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& InParams, FImportedEntity* OutImportedEntity) override;

};
