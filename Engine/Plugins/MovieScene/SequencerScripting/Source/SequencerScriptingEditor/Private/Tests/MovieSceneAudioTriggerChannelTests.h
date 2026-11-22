// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Channels/MovieSceneAudioTriggerChannel.h"
#include "MovieSceneSection.h"

#include "MovieSceneAudioTriggerChannelTests.generated.h"

/** Section with one audio trigger channel, standing in for an audio section whose sound has a trigger input. */
UCLASS(Hidden, Transient, HideDropdown, NotBlueprintType, NotBlueprintable)
class UMovieSceneAudioTriggerTestSection : public UMovieSceneSection
{
	GENERATED_BODY()

public:
	virtual EMovieSceneChannelProxyType CacheChannelProxy() override;

	UPROPERTY()
	FMovieSceneAudioTriggerChannel Trigger;
};
