// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "AnimGenOfflineGeneratorEntitySystem.generated.h"


UCLASS(MinimalAPI)
class UAnimGenOfflineGeneratorEntitySystem
	: public UMovieSceneEntitySystem
{
	GENERATED_BODY()

public:
	explicit UAnimGenOfflineGeneratorEntitySystem(const FObjectInitializer& ObjInit);

private:
	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
};
