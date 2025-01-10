// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaStreamObjectHandlerManager.h"

#include "IMediaAssetsModule.h"
#include "Engine/Engine.h"
#include "IMediaStreamObjectHandler.h"
#include "MediaPlayer.h"
#include "MediaPlaylist.h"
#include "MediaSource.h"
#include "MediaStream.h"
#include "MediaStreamModule.h"
#include "Modules/ModuleManager.h"

FMediaStreamObjectHandlerManager& FMediaStreamObjectHandlerManager::Get()
{
	static FMediaStreamObjectHandlerManager Manager;
	return Manager;
}

bool FMediaStreamObjectHandlerManager::CanHandleObject(const UClass* InClass) const
{
	if (!IsValid(InClass))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Class in FMediaStreamObjectHandlerManager::CanHandleObject"));
		return false;
	}

	return GetHandler(InClass).IsValid();
}

bool FMediaStreamObjectHandlerManager::CanHandleObject(const UObject* InObject) const
{
	if (!IsValid(InObject))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Object in FMediaStreamObjectHandlerManager::CanHandleObject"));
		return false;
	}

	return CanHandleObject(InObject->GetClass());
}

UMediaPlayer* FMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer(UMediaStream* InMediaStream, UObject* InSourceObject, UMediaPlayer* InCurrentPlayer) const
{
	if (!IsValid(InMediaStream))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Media Stream in FUMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer"));
		return nullptr;
	}

	if (!IsValid(InSourceObject))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Object in FUMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer"));
		return nullptr;
	}

	if (InCurrentPlayer)
	{
		if (UMediaSource* MediaSource = Cast<UMediaSource>(InSourceObject))
		{
			if (InCurrentPlayer->OpenSource(MediaSource))
			{
				return InCurrentPlayer;
			}
		}
		else if (UMediaPlaylist* Playlist = Cast<UMediaPlaylist>(InSourceObject))
		{
			if (InCurrentPlayer->OpenPlaylist(Playlist))
			{
				return InCurrentPlayer;
			}
		}
	}

	if (TSharedPtr<IMediaStreamObjectHandler> Handler = GetHandler(InSourceObject->GetClass()))
	{
		UMediaPlayer* MediaPlayer = Handler->CreateOrUpdatePlayer(InMediaStream, InSourceObject, InCurrentPlayer);

		if (!MediaPlayer)
		{
			UE_LOG(LogMediaStream, Error, TEXT("Failed to create Media Player in FUMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer [%s] [%s]"), *InSourceObject->GetClass()->GetName(), *InSourceObject->GetName());
			return nullptr;
		}

		return MediaPlayer;
	}

	if (IMediaAssetsModule* MediaAssetsModule = FModuleManager::LoadModulePtr<IMediaAssetsModule>("MediaAssets"))
	{
		UObject* PlayerProxy = nullptr;
		UMediaPlayer* MediaPlayer = MediaAssetsModule->GetPlayerFromObject(InSourceObject, PlayerProxy);

		if (!MediaPlayer)
		{
			UE_LOG(LogMediaStream, Error, TEXT("No player for Object in FUMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer [%s] [%s]"), *InSourceObject->GetClass()->GetName(), *InSourceObject->GetName());
			return nullptr;
		}

		return MediaPlayer;
	}

	UE_LOG(LogMediaStream, Error, TEXT("Unable to get Media Assets Module in FUMediaStreamObjectHandlerManager::CreateOrUpdateMediaPlayer [%s] [%s]"), *InSourceObject->GetClass()->GetName(), *InSourceObject->GetName());
	return nullptr;
}

bool FMediaStreamObjectHandlerManager::HasObjectHandler(const UClass* InClass) const
{
	if (!IsValid(InClass))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Class in FMediaStreamObjectHandlerManager::HasObjectHandler"));
		return false;
	}

	return Handlers.Contains(InClass->GetFName());
}

bool FMediaStreamObjectHandlerManager::HasObjectHandler(const UObject* InObject) const
{
	if (!IsValid(InObject))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Object in FMediaStreamObjectHandlerManager::HasObjectHandler"));
		return false;
	}

	return HasObjectHandler(InObject->GetClass());
}

TSharedPtr<IMediaStreamObjectHandler> FMediaStreamObjectHandlerManager::GetHandler(const UClass* InClass) const
{
	for (const UClass* Class = InClass; Class; Class = Class->GetSuperClass())
	{
		const FName ClassName = Class->GetFName();

		if (const TSharedRef<IMediaStreamObjectHandler>* HandlerPtr = Handlers.Find(ClassName))
		{
			return *HandlerPtr;
		}
	}

	return nullptr;
}

bool FMediaStreamObjectHandlerManager::RegisterObjectHandler(const UClass* InClass, const TSharedRef<IMediaStreamObjectHandler>& InHandler)
{
	if (!IsValid(InClass))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Class in FMediaStreamObjectHandlerManager::RegisterObjectHandler"));
		return false;
	}

	const FName ClassName = InClass->GetFName();

	if (Handlers.Contains(ClassName))
	{
		return false;
	}

	Handlers.Add(ClassName, InHandler);

	return true;
}

TSharedPtr<IMediaStreamObjectHandler> FMediaStreamObjectHandlerManager::UnregisterObjectHandler(const UClass* InClass)
{
	if (!IsValid(InClass))
	{
		UE_LOG(LogMediaStream, Error, TEXT("Invalid Class in FMediaStreamObjectHandlerManager::UnregisterObjectHandler"));
		return nullptr;
	}

	const FName ClassName = InClass->GetFName();

	if (const TSharedRef<IMediaStreamObjectHandler>* HandlerPtr = Handlers.Find(ClassName))
	{
		TSharedRef<IMediaStreamObjectHandler> Handler = *HandlerPtr;
		Handlers.Remove(ClassName);

		return Handler;
	}

	return nullptr;
}
