// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "StructUtils/InstancedStruct.h"
#include "Containers/ContainersFwd.h"
#include "Containers/Map.h"
#include "Templates/SharedPointer.h"
#include "AnimSequencerInstanceProxy.h"
#include "Systems/MovieSceneRootMotionSystem.h"
#include "MovieSceneAnimMixerSystem.generated.h"

struct FAnimNextEvaluationTask;

namespace UE
{
	namespace AnimNext
	{
		struct FEvaluationProgram;
	}
}

struct FMovieSceneAnimMixerEntry
{
	UE::MovieScene::FMovieSceneEntityID EntityID;
	TSharedPtr<FAnimNextEvaluationTask> EvalTask;
	double PoseWeight = 1.0;
	int32 Priority = 0;
	bool bAdditive = false;
	bool bRequiresBlend = true;
	TOptional<FMovieSceneRootMotionSettings> RootMotionSettings;
	FORCEINLINE bool operator<(const FMovieSceneAnimMixerEntry& RHS) const
	{
		return Priority < RHS.Priority;
	}
};

// Key into the mixer map- one mixer per bound object per animation target

struct FMovieSceneAnimMixerKey
{
	FObjectKey BoundObjectKey;
	TInstancedStruct<FMovieSceneMixedAnimationTarget> Target;		

	/** Equality operator */
	friend bool operator==(const FMovieSceneAnimMixerKey& A, const FMovieSceneAnimMixerKey& B)
	{
		return A.BoundObjectKey == B.BoundObjectKey && A.Target == B.Target;
	}

	/** Generate a type hash from this component */
	friend uint32 GetTypeHash(const FMovieSceneAnimMixerKey& AnimMixerKey)
	{
		return HashCombineFast(GetTypeHash(AnimMixerKey.BoundObjectKey), AnimMixerKey.Target.IsValid() ? AnimMixerKey.Target.GetScriptStruct()->GetStructTypeHash(&AnimMixerKey.Target.Get()) : INDEX_NONE);
	}
};

// A single anim mixer, containing an array of mixer entries sorted by priority.

struct FMovieSceneAnimMixer
{
	UE::MovieScene::FMovieSceneEntityID MixerEntityID;
	TArray<FMovieSceneAnimMixerEntry> Entries;
	TSharedPtr<UE::AnimNext::FEvaluationProgram> EvaluationProgram;
	TSharedPtr<FMovieSceneMixerRootMotionComponentData> RootMotion;
};

// Takes in evaluation tasks with optional pose weight, masks, priority and a given animation target.
// Constructs a hierarchical 'mixer' per bound object per target. 
// Similar to blender systems, in a 'many to one' operation, each mixer will create an entity with a single evaluation task
// wrapping the full blend operation, with the target component. 
// This entity is then consumed by the appropriate target animation system in order to produce the result on the mesh.
UCLASS(MinimalAPI)
class UMovieSceneAnimMixerSystem
	: public UMovieSceneEntitySystem
{
public:

	GENERATED_BODY()

	UMovieSceneAnimMixerSystem(const FObjectInitializer& ObjInit);

	// Map of animation mixers
	TMap<FMovieSceneAnimMixerKey, FMovieSceneAnimMixer> Mixers;


private:

	virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;
	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
	virtual void OnCleanTaggedGarbage() override; 
	
	const TInstancedStruct<FMovieSceneMixedAnimationTarget> ResolveAnimationTarget(FObjectKey ObjectKey, const TInstancedStruct<FMovieSceneMixedAnimationTarget> InTarget);

	
};