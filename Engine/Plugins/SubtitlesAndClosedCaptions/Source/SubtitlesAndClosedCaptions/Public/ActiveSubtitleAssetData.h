// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once 

struct FSubtitleAssetData;

#include "Engine/TimerHandle.h"
#include "Subtitles/SubtitlesAndClosedCaptionsTypes.h"
#include "UObject/ObjectPtr.h"

#include "ActiveSubtitleAssetData.generated.h"

USTRUCT()
struct FActiveSubtitleAssetData
{
	GENERATED_BODY()

	UPROPERTY()
	FSubtitleAssetData Subtitle;

	// Whether this subtitle expires on its own timer or is removed by whoever queued it.
	UPROPERTY()
	ESubtitleTiming Timing = ESubtitleTiming::InternallyTimed;

	FTimerHandle DurationTimerHandle;
};
