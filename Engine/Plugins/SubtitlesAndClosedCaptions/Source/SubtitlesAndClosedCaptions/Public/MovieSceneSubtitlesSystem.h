// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "EntitySystem/MovieSceneEntityIDs.h"
#include "EntitySystem/MovieSceneEntitySystem.h"
#include "Subtitles/SubtitlesAndClosedCaptionsTypes.h"
#include "Templates/Tuple.h"
#include "UObject/ObjectMacros.h"

#include "MovieSceneSubtitlesSystem.generated.h"

/**
 *  Queues and stops the cues of Sequencer subtitle sections as the playhead enters and leaves each cue's window.
 *
 *  Cues are queued as ESubtitleTiming::ExternallyTimed, so a cue is displayed for as long as the playhead is inside
 *  its window, however long that takes in real time. Each evaluation diffs the cues under the playhead against the
 *  cues already queued and sends only the difference, which is also what resolves jumps and scrubs.
 */
UCLASS()
class UMovieSceneSubtitlesSystem : public UMovieSceneEntitySystem
{
	GENERATED_BODY()

public:

	UMovieSceneSubtitlesSystem(const FObjectInitializer& ObjInit);
	virtual ~UMovieSceneSubtitlesSystem();

	//~ UMovieSceneEntitySystem members
	virtual void OnLink() override;
	virtual void OnSchedulePersistentTasks(UE::MovieScene::IEntitySystemScheduler* TaskScheduler) override;
	virtual void OnRun(FSystemTaskPrerequisites& InPrerequisites, FSystemSubsequentTasks& Subsequents) override;
	virtual void OnUnlink() override;
	virtual void OnCleanTaggedGarbage() override;

	// Diffs one entity's cues under the playhead against its queued cues, buffering the difference for ::FlushPendingCues.
	void SetDesiredCues(UE::MovieScene::FMovieSceneEntityID EntityID, TArray<FSubtitleAssetData>&& DesiredCues);

	// Sends the buffered stops, then the buffered starts.
	void FlushPendingCues();

private:

	// Stops the cues of entities that are going away, while they're still in the entity manager.
	void StopCuesForUnlinkedEntities();

	// A linker being reset or destroyed abandons its systems without unlinking them, so OnUnlink never runs.
	void HandleAbandonLinker(UMovieSceneEntitySystemLinker* InLinker);

	void StopAllQueuedCues();

	// Take and give up one entity's hold on a cue, buffering a start for the first holder and a stop for the last.
	void AcquireCue(const FSubtitleAssetData& Cue);
	void ReleaseCue(const FSubtitleAssetData& Cue);

	TPair<FSubtitleAssetData, int32>* FindQueuedCue(const FSubtitleAssetData& Cue);

	// Cues currently queued with USubtitlesSubsystem, per section entity. Stores values rather than indices into the
	// Subtitle asset, so an asset edited while it's on screen diffs as a stop of the old cue and a start of the new.
	TMap<UE::MovieScene::FMovieSceneEntityID, TArray<FSubtitleAssetData>> QueuedCuesByEntity;

	// How many entities hold each queued cue. USubtitlesSubsystem identifies subtitles by value, so entities sharing a
	// cue share one entry in its queue and it can only be stopped once the last of them has let go.
	TArray<TPair<FSubtitleAssetData, int32>> QueuedCueRefCounts;

	TArray<FSubtitleAssetData> PendingStops;
	TArray<FSubtitleAssetData> PendingStarts;
};
