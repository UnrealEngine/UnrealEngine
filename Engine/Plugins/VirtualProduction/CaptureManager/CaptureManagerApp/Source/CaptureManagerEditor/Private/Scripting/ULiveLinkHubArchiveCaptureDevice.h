// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ULiveLinkHubCaptureDevice.h"

#include "ULiveLinkHubArchiveCaptureDevice.generated.h"


UCLASS(BlueprintType)
class CAPTUREMANAGEREDITOR_API ULiveLinkHubArchiveCaptureDevice : public ULiveLinkHubCaptureDevice
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Location)
	FString ArchivePath;

private:
	virtual TMap<FString, FPropertyValue> GetCreationParameters() override;
};

