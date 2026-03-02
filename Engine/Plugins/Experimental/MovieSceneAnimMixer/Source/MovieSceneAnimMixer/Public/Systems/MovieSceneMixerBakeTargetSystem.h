// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "AnimMixerBakeEvaluation.h"
#include "EntitySystem/MovieSceneEntitySystem.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "MovieSceneMixerBakeTargetSystem.generated.h"

struct FAnimNextEvaluationTask;

namespace UE::UAF
{
	struct FEvaluationVM;
	struct FKeyframeState;
}

// Hidden target struct used during bake evaluation to tell the target system
// to cache results instead of applying them. Never user-facing.
USTRUCT(meta=(Hidden))
struct FMovieSceneMixerBakeTarget : public FMovieSceneMixedAnimationTarget
{
	GENERATED_BODY()

	UE::MovieScene::AnimMixerBakeEvaluation::FBakeFilter Filter;
};

// Entity system that captures mixer evaluation results during bake evaluation.
// When bBakeActive is true, this system executes mixer programs in a temporary
// VM and stores results (root motion transform + keyframe) instead of applying
// them to any skeletal mesh.
UCLASS(MinimalAPI)
class UMovieSceneMixerBakeTargetSystem : public UMovieSceneEntitySystem
{
	GENERATED_BODY()

public:

	UMovieSceneMixerBakeTargetSystem(const FObjectInitializer& Init);

	// Result from a single bake evaluation frame. One per mixer entity that
	// matches FMovieSceneMixerBakeTarget during a flush. 
	struct FBakedResult
	{
		TUniquePtr<UE::UAF::FKeyframeState> Keyframe;
		FTransform RootMotionTransform = FTransform::Identity;
	};

	// Accumulated baked results, populated during bake evaluation
	TArray<FBakedResult> BakedResults;

	// When true, the system captures results instead of being a no-op
	bool bBakeActive = false;

private:

	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
};
