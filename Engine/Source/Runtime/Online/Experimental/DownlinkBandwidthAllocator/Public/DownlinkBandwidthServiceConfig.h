// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "DownlinkBandwidthAllocatorInterface.h"
#include "DownlinkBandwidthServiceConfig.generated.h"


#define UE_API DOWNLINKBANDWIDTHALLOCATOR_API

USTRUCT()
struct FBandwidthServiceInitialConfigData
{
	GENERATED_BODY()

public:
	FBandwidthServiceInitialConfigData() {};
	~FBandwidthServiceInitialConfigData() {};

	UPROPERTY(Config)
	FString ServiceName;

	UPROPERTY(Config)
	bool bActiveConnection = false;

	// The manager will prefer the minimum between this and the distributed bandwidth, 
	// and is intended for usage with items such as write protection.
	UPROPERTY(Config)
	int32 BandwidthThrottleLimitInKbps = 0;

	// This will be preferred over the distributed bandwidth, if the distribution 
	// is too low and if the bandwidth is available. Can lead to starvation.
	UPROPERTY(Config)
	int32 GuaranteedBandwidthInKbps = 0;

	// Config String to identify applicable enum value
	UPROPERTY(Config)
	FString GameplayPriorityString;

	// Config String to identify applicable enum value
	UPROPERTY(Config)
	FString IdlePriorityString;
};

UCLASS(config = Engine, MinimalAPI)
class UDownlinkBandwidthServiceConfig : public UObject
{
	GENERATED_BODY()

public:
	UDownlinkBandwidthServiceConfig() {};

	UE_API virtual void PostReloadConfig(class FProperty* PropertyThatWasLoaded) override;

	void UpdateInterface();

	UPROPERTY(Config)
	TArray<FBandwidthServiceInitialConfigData> ConfiguredServices;
};
#undef UE_API