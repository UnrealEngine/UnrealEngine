// Copyright Epic Games, Inc. All Rights Reserved.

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
