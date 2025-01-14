// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "MovieSceneRootMotionSystem.generated.h"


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

	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;

};