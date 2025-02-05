// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"

#include "GenericLiveLinkDeviceHelper.generated.h"

UCLASS(BlueprintType)
class GENERICLIVELINKDEVICE_API UGenericLiveLinkDeviceHelper : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintCallable, Category = Helper)
	ULiveLinkDevice* CreateArchiveDevice(FString InName, FString InStoragePath) const;

	UFUNCTION(BlueprintCallable, Category = Helper)
	ULiveLinkDevice* CreateNetworkDevice(FString InName, FString InIPAddress, int32 InPort) const;
};