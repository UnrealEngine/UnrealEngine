// Copyright Epic Games, Inc. All Rights Reserved.

#include "AsyncMessageBlueprintLibrary.h"

#include "AsyncMessageWorldSubsystem.h"
#include "AsyncMessageSystemBase.h"
#include "AsyncMessageSystemLogs.h"
#include "Engine/Engine.h"	// For GEnngine 

bool UAsyncMessageSystemBlueprintLibrary::QueueAsyncMessageForBroadcast(
	UObject* WorldContextObject,
	const FAsyncMessageId& MessageId,
	const FInstancedStruct& Payload)
{
	check(GEngine);
	UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
	if (!World)
	{
		UE_LOG(LogAsyncMessageSystem, Error, TEXT("[%hs] Failed to queue message '%s' for broadcasting: Unable to find a world."),
			__func__, *MessageId.ToString());
		
		return false;
	}

	TSharedPtr<FAsyncMessageSystemBase> Sys = UAsyncMessageWorldSubsystem::GetSharedMessageSystem(World);
	if (!Sys.IsValid())
	{
		UE_LOG(LogAsyncMessageSystem, Error, TEXT("[%hs] Failed to queue message '%s' for broadcasting: Unable to find a message system for world '%s'."),
			__func__, *MessageId.ToString(),  *GetNameSafe(World));
		
		return false;
	}

	return Sys->QueueMessageForBroadcast(MessageId, Payload);
}

FString UAsyncMessageSystemBlueprintLibrary::Conv_AsyncMessageIdToString(const FAsyncMessageId& MessageId)
{
	return MessageId.ToString();
}
