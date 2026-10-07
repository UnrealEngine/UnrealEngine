// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Channels/MovieSceneFloatChannel.h"
#include "MovieSceneSection.h"
#include "Tracks/MovieSceneSubTrack.h"

#include "MovieSceneTrackExtensionsTests.generated.h"

UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class UMovieSceneFailingFactoryTrack : public UMovieSceneSubTrack
{
	GENERATED_BODY()

public:
	virtual UMovieSceneSection* CreateNewSection() override;
};

/** Section whose two float channels share one name, so name-based channel lookup is ambiguous. */
UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class UMovieSceneDuplicateChannelNameSection : public UMovieSceneSection
{
	GENERATED_BODY()

public:
	virtual EMovieSceneChannelProxyType CacheChannelProxy() override;

	UPROPERTY()
	FMovieSceneFloatChannel First;

	UPROPERTY()
	FMovieSceneFloatChannel Second;
};
