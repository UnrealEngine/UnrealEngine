// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectHandlers/MediaStreamMediaPlaylistHandler.h"

#include "IMediaStreamPlayer.h"
#include "MediaPlayer.h"
#include "MediaPlayerFacade.h"
#include "MediaPlaylist.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"
#include "MediaStreamUtils.h"

UClass* FMediaStreamMediaPlaylistHandler::GetClass()
{
	return UMediaPlaylist::StaticClass();
}

UMediaPlayer* FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer(const FMediaStreamObjectHandlerCreatePlayerParams& InParams)
{
	if (!InParams.MediaStream)
	{
		UE_LOGF(LogMediaStream, Error, "Invalid Media Stream in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
		return nullptr;
	}

	if (!InParams.Source)
	{
		UE_LOGF(LogMediaStream, Error, "Invalid Source Object in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
		return nullptr;
	}

	IMediaStreamPlayer* MediaStreamPlayer = InParams.MediaStream->GetPlayer().GetInterface();

	if (!MediaStreamPlayer)
	{
		UE_LOGF(LogMediaStream, Error, "Invalid Media Stream Player in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
		return nullptr;
	}

	UMediaPlaylist* MediaPlaylist = Cast<UMediaPlaylist>(InParams.Source);

	if (!MediaPlaylist)
	{
		UE_LOGF(LogMediaStream, Error, "Invalid Media Playlist in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
		return nullptr;
	}

	const TSharedPtr<FMediaTextureSampleQueue> TextureSampleQueue = MediaStreamPlayer->GetTextureSampleQueue();

	// Players don't initialize correctly if they don't have a video sink when they open the media source.
	const auto PrimePlayerForOpen = [&TextureSampleQueue](const UMediaPlayer& InPlayer)
	{
		if (TextureSampleQueue)
		{
			InPlayer.GetPlayerFacade()->AddVideoSampleSink(TextureSampleQueue.ToSharedRef());
		}
	};

	if (InParams.CurrentPlayer)
	{
		UMediaSource* FirstPlaylistEntry = MediaPlaylist->Get(0);

		if (InParams.bCanOpenSource)
		{
			PrimePlayerForOpen(*InParams.CurrentPlayer);
		}

		const bool bIsValidPlayer = InParams.bCanOpenSource
			? InParams.CurrentPlayer->OpenPlaylist(MediaPlaylist)
			: (!FirstPlaylistEntry || InParams.CurrentPlayer->CanPlaySource(FirstPlaylistEntry));

		if (bIsValidPlayer)
		{
			return InParams.CurrentPlayer;
		}
	}

	if (!InParams.bCanOpenSource)
	{
		UE_LOGF(LogMediaStream, Error, "Cannot create new player at the moment in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
		return nullptr;
	}

	UMediaPlayer* MediaPlayer = NewObject<UMediaPlayer>(InParams.MediaStream);

	if (!IsRunningCommandlet())
	{
		PrimePlayerForOpen(*MediaPlayer);

		if (!MediaPlayer->OpenPlaylist(MediaPlaylist))
		{
			UE_LOGF(LogMediaStream, Error, "Unable to create player for Media Playlist in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer");
			return nullptr;
		}
	}

	return MediaPlayer;
}
