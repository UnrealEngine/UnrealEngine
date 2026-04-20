// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/DelegateCombinations.h"

#include "CacheSettings.generated.h"

#define UE_API AUDIOINSIGHTS_API

USTRUCT()
struct FCacheSettings
{
	GENERATED_BODY()

	static constexpr uint32 MinCacheSizeMB = 8u;
	static constexpr uint32 MaxCacheSizeMB = 512u;
	static constexpr uint32 DefaultCacheSizeMB = 32u;

	/** Whether to show cache stats in the Audio Insights toolbar. */
	UPROPERTY(EditAnywhere, config, Category = Cache)
	bool bShowCacheStats = true;

	/** Maximum cache size. Changing this value will reset the current cache. */
	UPROPERTY(EditAnywhere, config, Category = Cache, meta = (
		DisplayName = "Cache Size",
		ToolTip = "Maximum cache size in megabytes (default: 32). Changing this value will reset the current cache.",
		ClampMin = "8", UIMin = "8",
		ClampMax = "512", UIMax = "512",
		Units = "Megabytes"))
	uint32 CacheSizeMB = DefaultCacheSizeMB;

	DECLARE_MULTICAST_DELEGATE(FOnCacheSizeSettingsChanged);
	static UE_API FOnCacheSizeSettingsChanged OnCacheSizeSettingsChanged;
};

#undef UE_API
