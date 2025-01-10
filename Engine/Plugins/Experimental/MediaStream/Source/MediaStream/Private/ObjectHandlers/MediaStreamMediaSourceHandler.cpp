// Copyright Epic Games, Inc. All Rights Reserved.

#include "ObjectHandlers/MediaStreamMediaSourceHandler.h"

#include "IMediaStreamPlayer.h"
#include "MediaPlayer.h"
#include "MediaSource.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"

UClass* FMediaStreamMediaSourceHandler::GetClass()
{
	return UMediaSource::StaticClass();
}

UMediaPlayer* FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer(UMediaStream* InMediaStream, UObject* InObject, UMediaPlayer* InCurrentPlayer)
{
	if (!InMediaStream)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	if (!InObject)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Source Object in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	IMediaStreamPlayer* MediaStreamPlayer = InMediaStream->GetPlayer().GetInterface();

	if (!MediaStreamPlayer)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream Player in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	UMediaSource* MediaSource = Cast<UMediaSource>(InObject);

	if (!MediaSource)
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Source in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	if (InCurrentPlayer && InCurrentPlayer->OpenSource(MediaSource))
	{
		return InCurrentPlayer;
	}

	UMediaPlayer* MediaPlayer = NewObject<UMediaPlayer>(InMediaStream, NAME_None, RF_Transactional);
	const FMediaPlayerOptions Options = MediaStreamPlayer->GetPlayerConfig().CreateOptions(MediaStreamPlayer->GetRequestedSeekTime());

	if (!MediaPlayer->OpenSourceWithOptions(MediaSource, Options))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Unable to create player for Media Source in FMediaStreamMediaSourceHandler::CreateOrUpdatePlayer"));
		return nullptr;
	}

	return MediaPlayer;
}
