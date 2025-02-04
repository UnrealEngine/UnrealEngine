// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "IngestCapability_TakeInformation.generated.h"

namespace UE::CaptureManager
{
using FTakeId = int32;
}

UCLASS()
class LIVELINKCAPABILITIES_API UIngestCapability_TakeInformation : public UObject
{
	GENERATED_BODY()

public:

	UPROPERTY()
	FString DeviceName;

	UPROPERTY()
	FString SlateName;

	UPROPERTY()
	int32 TakeNumber = -1;

	UPROPERTY()
	FDateTime DateTime;
};

