// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubtitlesBlueprintFunctionLibrary.h"

#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubtitlesBlueprintFunctionLibrary)

void USubtitlesBlueprintFunctionLibrary::QueueSubtitlesFromAsset(const USubtitleAssetUserData* SubtitleAsset, const ESubtitleTiming Timing)
{
	if (IsValid(SubtitleAsset))
	{
		for (const FSubtitleAssetData& Subtitle : SubtitleAsset->Subtitles)
		{
			FQueueSubtitleParameters Params{ Subtitle };
			FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(Params, Timing);
		}
	}
	return;
}

void USubtitlesBlueprintFunctionLibrary::QueueSubtitle(const FSubtitleAssetData& Subtitle, const ESubtitleTiming Timing)
{
	FQueueSubtitleParameters Params{ Subtitle };
	FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(Params, Timing);
}

bool USubtitlesBlueprintFunctionLibrary::IsSubtitleActive(const FSubtitleAssetData& Subtitle)
{
	if (!FSubtitlesAndClosedCaptionsDelegates::IsSubtitleActive.IsBound())
	{
		return false;
	}
	return FSubtitlesAndClosedCaptionsDelegates::IsSubtitleActive.Execute(Subtitle);
}

void USubtitlesBlueprintFunctionLibrary::StopSubtitle(const FSubtitleAssetData& Subtitle)
{
	FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
}

void USubtitlesBlueprintFunctionLibrary::StopAllSubtitles()
{
	FSubtitlesAndClosedCaptionsDelegates::StopAllSubtitles.ExecuteIfBound();
}
