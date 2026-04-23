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

	static constexpr float MinNudgeStepSeconds = 0.1f;
	static constexpr float MaxNudgeStepSeconds = 5.0f;
	static constexpr float DefaultNudgeStepSeconds = 0.5f;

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

	/** Amount the cache playhead moves when nudged back or forward. */
	UPROPERTY(EditAnywhere, config, Category = Cache, meta = (
		DisplayName = "Cache Nudge Step",
		ToolTip = "Amount in seconds the cache playhead moves when nudged back or forward (default: 0.5).",
		ClampMin = "0.1", UIMin = "0.1",
		ClampMax = "5.0", UIMax = "5.0",
		Units = "Seconds"))
	float NudgeStepSeconds = DefaultNudgeStepSeconds;

	DECLARE_MULTICAST_DELEGATE(FOnCacheSizeSettingsChanged);
	static UE_API FOnCacheSizeSettingsChanged OnCacheSizeSettingsChanged;
};

#undef UE_API
