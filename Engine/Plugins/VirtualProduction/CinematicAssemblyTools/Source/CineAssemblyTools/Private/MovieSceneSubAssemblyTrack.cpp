// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneSubAssemblyTrack.h"

#include "MovieSceneSubAssemblySection.h"

UMovieSceneSubAssemblyTrack::UMovieSceneSubAssemblyTrack(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

UMovieSceneSection* UMovieSceneSubAssemblyTrack::CreateNewSection()
{
	return NewObject<UMovieSceneSubAssemblySection>(this, NAME_None, RF_Transactional);
}
