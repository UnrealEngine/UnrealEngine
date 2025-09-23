// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovieSceneAudioControlBusSection.h"
#include "EntitySystem/MovieSceneEntityIDs.h"

#include "MovieSceneAudioModulationComponentTypes.generated.h"

/** Component data for control bus tracks tracks */
USTRUCT()
struct FMovieSceneAudioControlBusComponentData
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UMovieSceneAudioControlBusSection> Section = nullptr;
};

struct FMovieSceneAudioModulationComponentTypes
{
public:
	AUDIOMODULATION_API ~FMovieSceneAudioModulationComponentTypes();

	static AUDIOMODULATION_API FMovieSceneAudioModulationComponentTypes* Get();
	static AUDIOMODULATION_API void Destroy();

	UE::MovieScene::TComponentTypeID<FMovieSceneAudioControlBusComponentData> AudioControlBus;

private:
	FMovieSceneAudioModulationComponentTypes();
};