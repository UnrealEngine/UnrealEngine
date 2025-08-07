// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkFreeDConnectionSettings.generated.h"

USTRUCT()
struct LIVELINKFREED_API FLiveLinkFreeDConnectionSettings
{
	GENERATED_BODY()

public:
	/** Local interface IP address */
	UPROPERTY(EditAnywhere, Category = "Connection Settings")
	FString IPAddress = TEXT("0.0.0.0");

	/** UDP port number */
	UPROPERTY(EditAnywhere, Category = "Connection Settings")
	uint16 UDPPortNumber = 40000;
};
