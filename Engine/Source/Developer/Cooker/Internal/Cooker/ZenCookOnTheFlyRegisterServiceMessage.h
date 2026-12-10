// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

#include "ZenCookOnTheFlyRegisterServiceMessage.generated.h"

#define UE_API COOKER_API

/** A cook-on-the-fly server publishes it so the editor of the same user, machine and project connects to it. */
USTRUCT()
struct FZenCookOnTheFlyRegisterServiceMessage
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = "Message")
	FString ServiceId;

	UPROPERTY(EditAnywhere, Category = "Message")
	int32 Port = -1;

	/** The id the server and the editor of the same user, machine and project both arrive at. */
	UE_API static FString GenerateServiceId();
};

#undef UE_API
