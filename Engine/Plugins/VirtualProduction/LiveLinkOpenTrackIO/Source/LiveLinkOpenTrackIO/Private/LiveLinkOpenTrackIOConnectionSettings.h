// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "LiveLinkSourceSettings.h"

#include "LiveLinkOpenTrackIOConnectionSettings.generated.h"

USTRUCT()
struct LIVELINKOPENTRACKIO_API FLiveLinkOpenTrackIOConnectionSettings
{
	GENERATED_BODY()

	/** The Source Number is a user-configurable 8-bit value that determines the multicast IP address for a specific Source from a Producer. */
	UPROPERTY(EditAnywhere, meta = (ClampMin = "1", ClampMax = "200", UIMin = "1", UIMax = "200"), Category = "Settings")
	uint8 SourceNumber = 1;
};
