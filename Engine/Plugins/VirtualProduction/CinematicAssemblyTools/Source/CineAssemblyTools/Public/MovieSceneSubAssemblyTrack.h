// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tracks/MovieSceneSubTrack.h"

#include "MovieSceneSubAssemblyTrack.generated.h"

#define UE_API CINEASSEMBLYTOOLS_API

/**
 * A Track to hold SubAssemblies within a parent CineAssembly.
 * Used by the Schema Sequencer tool to support custom behavior above and beyond normal SubTracks
 */
UCLASS(BlueprintType, MinimalAPI)
class UMovieSceneSubAssemblyTrack : public UMovieSceneSubTrack
{
	GENERATED_BODY()

public:
	UMovieSceneSubAssemblyTrack(const FObjectInitializer& ObjectInitializer);

	//~ Begin UMovieSceneTrack interface
	UE_API virtual UMovieSceneSection* CreateNewSection() override;
	//~ End UMovieSceneTrack interface
};

#undef UE_API
