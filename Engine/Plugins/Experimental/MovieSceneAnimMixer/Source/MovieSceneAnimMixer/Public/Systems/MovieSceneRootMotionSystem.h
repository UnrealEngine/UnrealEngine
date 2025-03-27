// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "AnimSequencerInstanceProxy.h"
#include "EvaluationVM/EvaluationTask.h"
#include "Tickable.h"
#include "MovieSceneRootMotionSystem.generated.h"

enum class EMovieSceneRootMotionDestination : uint8;

class UMovieSceneAnimMixerSystem;
class UMovieSceneRootMotionSystem;

// Enum describing what space that root motion should be applied in.
UENUM()
enum class EMovieSceneRootMotionSpace : uint8
{
	// Root motion should be applied in animation space, meaning that it will be applied on top of the blended transform track and transform origin.
	AnimationSpace,
	// Root motion should be applied in world space, meaning that it will override any transform track or transform origin.
	WorldSpace
};

USTRUCT()
struct FSkeletalAnimationRootMotionOverride
{
	GENERATED_BODY()
	
	UPROPERTY()
	FTransform RootMotion = FTransform::Identity;
	
	UPROPERTY()
	FTransform PreviousTransform = FTransform::Identity;
	
	UPROPERTY()
	int32 ChildBoneIndex = INDEX_NONE;

	/** If true we use the ChildBoneIndex otherwise we use the root*/
	UPROPERTY()
	bool bBlendFirstChildOfRoot = false;
};

// Structure used for animation tracks to communicate to the mixer how they would like root motion handled if at all.
struct FMovieSceneRootMotionSettings
{
	TOptional<FSkeletalAnimationRootMotionOverride> RootMotionOverride;

	// What space to apply root motion in. Defaults to animation space.
	EMovieSceneRootMotionSpace RootMotionSpace = EMovieSceneRootMotionSpace::AnimationSpace;

	ESwapRootBone LegacySwapRootBone = ESwapRootBone::SwapRootBone_None;
};

// Structure that is shared between entities for handling the mixer's root motion result. 
// As this can get read/written from multiple threads, access is threadsafe.
struct FMovieSceneMixerRootMotionComponentData
{
public:
	TOptional<FTransform> GetSequenceAnimationTransform() const;
	void SetSequenceAnimationTransform(const FTransform& InTransform);

	TOptional<FQuat> GetInverseMeshToActorRotation() const;

	void Initialize();

public:

	TWeakObjectPtr<USceneComponent> OriginalBoundObject;

	// Where to apply the root motion
	TWeakObjectPtr<USceneComponent> Target;

	// EntityID for the anim mixer
	UE::MovieScene::FMovieSceneEntityID MixerEntityID;

	EMovieSceneRootMotionDestination RootDestination;

	FTransform ActorTransform;
	FTransform ComponentTransform;

private:
	// Blend output result of transform track calculations
	TOptional<FTransform> SequenceAnimationTransform;

	// Optional inverse mesh component to actor rotation used to offset any mesh component rotation where applicable.
	TOptional<FQuat> InverseMeshToActorRotation;

	mutable FTransactionallySafeRWLock RootMotionLock;
};

// Task that converts the root motion attribute on the top pose of the pose stack to world space by adding on the blended transform track value.
USTRUCT()
struct FAnimNextConvertRootMotionToWorldSpaceTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextConvertRootMotionToWorldSpaceTask)

	FAnimNextConvertRootMotionToWorldSpaceTask() = default;
	FAnimNextConvertRootMotionToWorldSpaceTask(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData);

	static FAnimNextConvertRootMotionToWorldSpaceTask Make(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData);

	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

	TSharedPtr<FMovieSceneMixerRootMotionComponentData> RootMotionData;
};

// Task that gets the final mixed root transform and stores it in the root motion data for later application.
// TODO: it's not ideal that we're writing things outside of the animation system during an evaluation task. 
// Consider refactoring this once we have a way to hook into anim next post execution
USTRUCT()
struct FAnimNextStoreRootTransformTask : public FAnimNextEvaluationTask
{
	GENERATED_BODY()

	DECLARE_ANIM_EVALUATION_TASK(FAnimNextStoreRootTransformTask)

	FAnimNextStoreRootTransformTask() = default;
	FAnimNextStoreRootTransformTask(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData);

	static FAnimNextStoreRootTransformTask Make(const TSharedPtr<FMovieSceneMixerRootMotionComponentData>& InRootMotionData);

	virtual void Execute(UE::AnimNext::FEvaluationVM& VM) const override;

	TSharedPtr<FMovieSceneMixerRootMotionComponentData> RootMotionData;
};


// Takes in evaluation tasks on mixers.
// Mixes just the root motion attributes.
// Converts it from animation space to either additive actor or component space (based on which attribute used).
// Writes it out as an additive transform to be mixed alongside other transform track values.
UCLASS(MinimalAPI)
class UMovieSceneRootMotionSystem
	: public UMovieSceneEntitySystem
{
public:

	GENERATED_BODY()

	UMovieSceneRootMotionSystem(const FObjectInitializer& ObjInit);

private:

	virtual void OnLink() override;
	virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;
	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
};
