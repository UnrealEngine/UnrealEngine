// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectHandlers/MediaStreamMediaPlaylistHandler.h"

#include "MediaPlayer.h"
#include "MediaPlaylist.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"

UClass* FMediaStreamMediaPlaylistHandler::GetClass()
{
	return UMediaPlaylist::StaticClass();
}

UMediaPlayer* FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer(UMediaStream* InMediaStream, UObject* InObject, UMediaPlayer* InCurrentPlayer)
{
	if (!InMediaStream)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	if (!InObject)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Source Object in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	UMediaPlaylist* MediaPlaylist = Cast<UMediaPlaylist>(InObject);

	if (!MediaPlaylist)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Playlist in FMediaStreamMediaPlaylistHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	if (InCurrentPlayer && InCurrentPlayer->OpenPlaylist(MediaPlaylist))
	{
		return InCurrentPlayer;
	}

	UMediaPlayer* MediaPlayer = NewObject<UMediaPlayer>(InMediaStream);

	if (!MediaPlayer->OpenPlaylist(MediaPlaylist))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Unable to create player for Media Playlist in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	return MediaPlayer;
}
