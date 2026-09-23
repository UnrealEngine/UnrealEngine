// Copyright Epic Games, Inc. All Rights Reserved.

#include "MultiServerProxyGameMode.h"

#include "MultiServerReplicationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiServerProxyGameMode)

void AMultiServerProxyGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	UE_LOGF(LogMultiServerReplication, Log, "Proxy is running the minimal proxy game mode on map %ls.", *MapName);
}
