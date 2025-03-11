// Copyright Epic Games, Inc. All Rights Reserved.


#include "MovieSceneMediaPlayerStore.h"

#include "MediaPlayer.h"
#include "Misc/CoreDelegates.h"

namespace UE::MediaCompositing::Private
{
	static FSharedPersistentDataKey MediaPlayerDataContainerSharedKey(FMovieSceneSharedDataId::Allocate(), FMovieSceneEvaluationOperand());
}

FMovieSceneMediaPlayerStore::FMovieSceneMediaPlayerStore()
{
	OnEndFrameDelegateHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FMovieSceneMediaPlayerStore::OnEndFrame);
}

FMovieSceneMediaPlayerStore::~FMovieSceneMediaPlayerStore()
{
	FCoreDelegates::OnEndFrame.Remove(OnEndFrameDelegateHandle);
	CloseRemainingPlayers();
}

void FMovieSceneMediaPlayerStore::ScheduleMediaPlayerForRelease(const UObject* InPersistentObject, UMediaPlayer* InMediaPlayer)
{
	// Validation code -- There shouldn't be more than one player per section in the current design.
	if (UMediaPlayer** ExistingMediaPlayer = MediaPlayers.Find(InPersistentObject))
	{
		if (IsValid(*ExistingMediaPlayer) && *ExistingMediaPlayer != InMediaPlayer)
		{
			CloseMediaPlayer(*ExistingMediaPlayer);
		}
	}
	
	MediaPlayers.Add(InPersistentObject, InMediaPlayer);
}

UMediaPlayer* FMovieSceneMediaPlayerStore::TryAcquireMediaPlayer(const UObject* InPersistentObject)
{
	if (UMediaPlayer** FoundMediaPlayer = MediaPlayers.Find(InPersistentObject))
	{
		UMediaPlayer* MediaPlayer = *FoundMediaPlayer;
		MediaPlayers.Remove(InPersistentObject);
		return MediaPlayer;
	}
	return nullptr;
}

void FMovieSceneMediaPlayerStore::CloseMediaPlayer(UMediaPlayer* InMediaPlayer, bool bInCleanUpBeforeDestroy)
{
	if (IsValid(InMediaPlayer))
	{
		InMediaPlayer->Close();
		if (bInCleanUpBeforeDestroy)
		{
			InMediaPlayer->CleanUpBeforeDestroy();
		}
		InMediaPlayer->RemoveFromRoot();
	}
}

void FMovieSceneMediaPlayerStore::OnEndFrame()
{
	CloseRemainingPlayers();
}

void FMovieSceneMediaPlayerStore::CloseRemainingPlayers()
{
	for (const TPair<FObjectKey, UMediaPlayer*>& MediaPlayerEntry : MediaPlayers)
	{
		CloseMediaPlayer(MediaPlayerEntry.Value);
	}
	MediaPlayers.Reset();
}

FMovieSceneMediaPlayerStoreContainer::FMovieSceneMediaPlayerStoreContainer()
{
	MediaPlayerStore = MakeShared<FMovieSceneMediaPlayerStore>();
}

FMovieSceneMediaPlayerStoreContainer& FMovieSceneMediaPlayerStoreContainer::GetOrAdd(FPersistentEvaluationData& InPersistentData)
{
	return InPersistentData.GetOrAdd<FMovieSceneMediaPlayerStoreContainer>(UE::MediaCompositing::Private::MediaPlayerDataContainerSharedKey);
}
