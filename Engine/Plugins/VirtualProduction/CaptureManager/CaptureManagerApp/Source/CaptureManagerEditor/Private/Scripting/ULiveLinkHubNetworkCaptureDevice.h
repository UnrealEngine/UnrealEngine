// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ULiveLinkHubCaptureDevice.h"

#include "ULiveLinkHubNetworkCaptureDevice.generated.h"

UCLASS(BlueprintType)
class CAPTUREMANAGEREDITOR_API ULiveLinkHubNetworkCaptureDevice : public ULiveLinkHubCaptureDevice
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Connection)
	FString IPAddress;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Connection)
	int32 Port = 0;

private:
	virtual TMap<FString, FPropertyValue> GetCreationParameters() override;
};


