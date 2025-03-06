// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "AnimSequencerInstanceProxy.h"
#include "EvaluationVM/EvaluationTask.h"
#include "Tickable.h"
#include "MovieSceneRootMotionSystem.generated.h"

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

	/** If true we use the ChildBoneIndex otherwise we use the root*/
	UPROPERTY()
	bool bBlendFirstChildOfRoot = false;
	
	UPROPERTY()
	int32 ChildBoneIndex = INDEX_NONE;
	
	UPROPERTY()
	FTransform RootMotion = FTransform::Identity;
	
	UPROPERTY()
	FTransform PreviousTransform = FTransform::Identity;
};

// Structure used for animation tracks to communicate to the mixer how they would like root motion handled if at all.
struct FMovieSceneRootMotionSettings
{
	// Whether to apply root motion to the component or the actor.
	ESwapRootBone SwapRootBone = ESwapRootBone::SwapRootBone_None;

	// What space to apply root motion in. Defaults to animation space.
	EMovieSceneRootMotionSpace RootMotionSpace = EMovieSceneRootMotionSpace::AnimationSpace;

	TOptional<FSkeletalAnimationRootMotionOverride> RootMotionOverride;
};

// Structure that is shared between entities for handling the mixer's root motion result. 
// As this can get read/written from multiple threads, access is threadsafe.
struct FMovieSceneMixerRootMotionComponentData
{
public:
	TOptional<FTransform> GetSequenceAnimationTransform() const;
	void SetSequenceAnimationTransform(const FTransform& InTransform);

	TOptional<FQuat> GetInverseMeshToActorRotation() const;
	void SetInverseMeshToActorRotation(const FQuat& InInverseMeshToActorRotation);

	TOptional<FTransform> GetRootTransform() const;
	bool ConsumeRootTransform(FTransform& OutTransform);
	void SetRootTransform(const FTransform& InTransform);

	void Reset();

public:
		// Where to apply the root motion
		TWeakObjectPtr<USceneComponent> Target;

		// EntityID for the anim mixer
		UE::MovieScene::FMovieSceneEntityID MixerEntityID;

private:
	// Blend output result of transform track calculations
	TOptional<FTransform> SequenceAnimationTransform;

	// Optional inverse mesh component to actor rotation used to offset any mesh component rotation where applicable.
	TOptional<FQuat> InverseMeshToActorRotation;
	
	// Final mixed root transform
	TOptional<FTransform> RootTransform;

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
	, public FTickableGameObject
{
public:

	GENERATED_BODY()

	UMovieSceneRootMotionSystem(const FObjectInitializer& ObjInit);

	TMap<FObjectKey, TSharedPtr<FMovieSceneMixerRootMotionComponentData>>& GetData() { return RootMotionData; }

private:

	virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;
	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
	void FinishDestroy() override;

	/** FTickableGameObject interface */
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual bool IsTickable() const override { return !RootMotionData.IsEmpty(); }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UMovieSceneRootMotionSystem, STATGROUP_Tickables); }
	virtual void Tick(float DeltaSeconds) override { ApplyRootMotion(); }

	// Called by the Tick function to apply root motion after animation evaluation on the game thread
	void ApplyRootMotion();

	TMap<FObjectKey, TSharedPtr<FMovieSceneMixerRootMotionComponentData>> RootMotionData;

#if WITH_EDITOR
	void OnLink() override;
	void OnUnlink() override;
#endif

#if WITH_EDITORONLY_DATA
	FDelegateHandle OnBeginActorMovementHandle;
	FDelegateHandle OnEndActorMovementHandle;
	bool bActorBeingMoved = false;
#endif

	friend class FMovieSceneRootMotionHelper;


protected:

};