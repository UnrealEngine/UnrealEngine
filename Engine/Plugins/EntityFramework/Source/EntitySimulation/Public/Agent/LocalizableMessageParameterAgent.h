// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/OnlineReplStructs.h"
#include "Misc/NetworkGuid.h"

#include "LocalizableMessageParameterAgent.generated.h"

USTRUCT()
struct FLocalizableMessageParameterAgent
{
	GENERATED_BODY()

	UPROPERTY()
	FUniqueNetIdRepl Value;

	UPROPERTY()
	uint64 PawnNetGuid = FNetworkGUID().ObjectId;
};
