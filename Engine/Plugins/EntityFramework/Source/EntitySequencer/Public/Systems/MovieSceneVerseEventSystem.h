// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntitySystem/MovieSceneEntitySystem.h"
#include "Channels/MovieSceneVerseEventChannel.h"

#include "EntitySystem/MovieSceneSequenceInstanceHandle.h"
#include "MovieSceneVerseEventSystem.generated.h"

#define UE_API ENTITYSEQUENCER_API

namespace UE::MovieScene
{

struct FSharedPlaybackState;

}  // namespace UE::MovieScene

/**
 * Internal data fro the Verse event system.
 */
USTRUCT()
struct FMovieSceneVerseEventTriggerData
{
	GENERATED_BODY()

	UPROPERTY()
	FMovieSceneVerseEventPayload Payload;

	UPROPERTY()
	FGuid ObjectBindingID;

	UPROPERTY()
	FMovieSceneSequenceID SequenceID;

	UPROPERTY()
	FFrameTime RootTime;
};

/**
 * The Sequencer evaluation system that can invoke Verse functions at given times.
 */
UCLASS(MinimalAPI)
class UMovieSceneVerseEventSystem : public UMovieSceneEntitySystem
{
	GENERATED_BODY()

public:

	UE_API UMovieSceneVerseEventSystem(const FObjectInitializer& ObjInit);

	/** Adds an event to trigger during the next evaluation. */
	UE_API void AddEvent(UE::MovieScene::FInstanceHandle RootInstance, const FMovieSceneVerseEventTriggerData& TriggerData);

protected:

	// UMovieSceneEntitySystem interface
	UE_API virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;
	UE_API virtual bool IsRelevantImpl(UMovieSceneEntitySystemLinker* InLinker) const override;
	UE_API virtual void OnUnlink() override final;

private:

	using FSharedPlaybackState = UE::MovieScene::FSharedPlaybackState;

	bool HasEvents() const;
	void TriggerAllEvents();
	void TriggerEvents(TArrayView<const FMovieSceneVerseEventTriggerData> TriggerDatas, TSharedRef<const FSharedPlaybackState> SharedPlaybackState);

private:

	TMap< UE::MovieScene::FInstanceHandle, TArray<FMovieSceneVerseEventTriggerData> > EventsByRoot;
};

#undef UE_API

