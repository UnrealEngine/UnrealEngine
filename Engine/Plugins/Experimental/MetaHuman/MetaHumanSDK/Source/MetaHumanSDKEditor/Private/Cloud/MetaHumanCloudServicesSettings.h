// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "MetaHumanCloudServicesSettings.generated.h"

UENUM()
enum class EMetaHumanCloudServicesDdcPolicy
{
	NoCache,
	UseLocalDdc,
	UseSharedDdc,
	UseAnyDdc,	
};

/**
 * NOTE: Settings are in MetaHumanCharacter/Config/BaseMetaHumanCharacter.ini
 */
UCLASS(Config = MetaHumanSDK)
class UMetaHumanCloudServicesSettings : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY(Config)
	FString TextureSynthesisServiceUrl;
	UPROPERTY(Config)
	FString AutorigServiceUrl;
	UPROPERTY(Config)
	FString EulaUrl;
	UPROPERTY(Config)
	float Timeout;
	UPROPERTY(Config)
	float InitialPollInterval;
	UPROPERTY(Config)
	float RetryPollInterval;
	UPROPERTY(Config)
	int32 RetryCount;
	UPROPERTY(Config)
	EMetaHumanCloudServicesDdcPolicy DdcPolicy;
};
