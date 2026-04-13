// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CacheSettings.generated.h"

USTRUCT()
struct FCacheSettings
{
	GENERATED_BODY()

	/** Whether to show cache stats in the Audio Insights toolbar. */
	UPROPERTY(EditAnywhere, config, Category = Cache)
	bool bShowCacheStats = true;
};
