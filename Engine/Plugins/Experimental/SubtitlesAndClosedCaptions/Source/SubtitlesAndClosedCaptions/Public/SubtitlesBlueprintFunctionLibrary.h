// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"
#include "SubtitlesBlueprintFunctionLibrary.generated.h"

#define UE_API SUBTITLESANDCLOSEDCAPTIONS_API

class USubtitleWidget;

UCLASS(MinimalAPI, meta = (ScriptName = "SubtitlesLibrary"))
class USubtitlesBlueprintFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	// Queues all of the subtitles in a Subtitle asset, accounting for any delayed start offsets set for each.
	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API void QueueSubtitlesFromAsset(const USubtitleAssetUserData* SubtitleAsset, const ESubtitleTiming Timing = ESubtitleTiming::InternallyTimed);

	// Queues an individual subtitle from a struct, or a single entry in a Subtitle asset's array.
	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API void QueueSubtitle(const FSubtitleAssetData& Subtitle, const ESubtitleTiming Timing = ESubtitleTiming::InternallyTimed);

	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API bool IsSubtitleActive(const FSubtitleAssetData& Subtitle);

	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API void StopSubtitle(const FSubtitleAssetData& Subtitle);

	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API void StopAllSubtitles();

	UFUNCTION(BlueprintCallable, Category = Subtitles)
	static UE_API void ReplaceSubtitleWidget(const TSubclassOf<USubtitleWidget>& NewWidgetAsset);
};

#undef UE_API
