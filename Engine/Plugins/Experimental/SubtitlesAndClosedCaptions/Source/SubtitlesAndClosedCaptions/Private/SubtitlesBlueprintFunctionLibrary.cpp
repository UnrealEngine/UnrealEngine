// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubtitlesBlueprintFunctionLibrary.h"

#include "Engine/Engine.h"
#include "Subsystems/SubsystemBlueprintLibrary.h"
#include "SubtitlesSubsystem.h"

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

void USubtitlesBlueprintFunctionLibrary::ReplaceSubtitleWidget(const TSubclassOf<USubtitleWidget>& NewWidgetAsset)
{
	// ReplaceSubtitleWidget doesn't have a corresponding delegate call (no need to expose it to the engine), so we need to get the subsystem manually as a result.
	if (GEngine == nullptr)
	{
		return;
	}

	// Get the subtitles subsystem from the visible world.
	if (const UGameViewportClient* Viewport = GEngine->GameViewport)
	{
		const FWorldContext& WorldContext = GEngine->GetWorldContextFromGameViewportChecked(Viewport);
		UWorld* World = WorldContext.World();

		if (IsValid(World))
		{
			// ReplaceWidget is non-const, so no const pointers here.
			UWorldSubsystem* WorldSubsystem = USubsystemBlueprintLibrary::GetWorldSubsystem(World, USubtitlesSubsystem::StaticClass());
			USubtitlesSubsystem* SubtitlesSubsystem = Cast<USubtitlesSubsystem>(WorldSubsystem);

			if (IsValid(SubtitlesSubsystem))
			{
				SubtitlesSubsystem->ReplaceWidget(NewWidgetAsset);
			}
		}
	}
}
