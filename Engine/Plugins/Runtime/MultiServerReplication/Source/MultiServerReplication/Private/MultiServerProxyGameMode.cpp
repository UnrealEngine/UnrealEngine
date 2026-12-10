// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MultiServerProxyGameMode.h"

#include "MultiServerReplicationTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiServerProxyGameMode)

void AMultiServerProxyGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);

	UE_LOGF(LogMultiServerReplication, Log, "Proxy is running the minimal proxy game mode on map %ls.", *MapName);
}
