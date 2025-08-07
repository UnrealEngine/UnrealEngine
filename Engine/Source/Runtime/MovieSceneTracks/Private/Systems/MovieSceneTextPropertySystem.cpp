// Copyright Epic Games, Inc. All Rights Reserved.

#include "Systems/MovieSceneTextPropertySystem.h"
#include "MovieSceneTracksComponentTypes.h"
#include "Systems/TextChannelEvaluatorSystem.h"

UMovieSceneTextPropertySystem::UMovieSceneTextPropertySystem(const FObjectInitializer& InObjectInitializer)
	: Super(InObjectInitializer)
{
	BindToProperty(UE::MovieScene::FMovieSceneTracksComponentTypes::Get()->Text);
	if (HasAnyFlags(RF_ClassDefaultObject))
	{
		DefineImplicitPrerequisite(UTextChannelEvaluatorSystem::StaticClass(), GetClass());
	}
}

void UMovieSceneTextPropertySystem::OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents)
{
	Super::OnRun(InPrerequisites, Subsequents);
}
