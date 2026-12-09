// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Channels/MovieSceneVerseEventChannel.h"
#include "EntitySystem/IMovieSceneEntityProvider.h"
#include "MovieSceneSection.h"
#include "UObject/ObjectMacros.h"

#include "MovieSceneVerseEventSection.generated.h"

/**
 * A Sequencer section that can can invoke Verse functions at given times.
 */
UCLASS(MinimalAPI)
class UMovieSceneVerseEventSection 
	: public UMovieSceneSection
	, public IMovieSceneEntityProvider
{
	GENERATED_BODY()

public:

	UMovieSceneVerseEventSection();

	/** Gets the keyframe channel for the events. */
	FMovieSceneVerseEventChannel& GetEventChannel() { return EventChannel; }
	/** Gets the keyframe channel for the events. */
	const FMovieSceneVerseEventChannel& GetEventChannel() const { return EventChannel; }

public:

	// IMovieSceneEntityProvider interface
	virtual bool PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder) override;
	virtual void ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;

private:

	/** The event channel. */
	UPROPERTY()
	FMovieSceneVerseEventChannel EventChannel;
};

