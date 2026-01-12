// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tracks/MovieSceneSubTrack.h"

#include "MovieSceneSubAssemblyTrack.generated.h"

/**
 * A Track to hold SubAssemblies within a parent CineAssembly.
 * Used by the Schema Sequencer tool to support custom behavior above and beyond normal SubTracks
 */
UCLASS()
class UMovieSceneSubAssemblyTrack : public UMovieSceneSubTrack
{
	GENERATED_BODY()

public:
	UMovieSceneSubAssemblyTrack(const FObjectInitializer& ObjectInitializer);
};
