// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubtitlesAudioSubsystem.h"

#include "ActiveSound.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

void USubtitlesAudioSubsystem::NotifyActiveSoundCreated(FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (const UAssetUserData * Subtitle{ Sound->GetAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()) })
		{
			FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ *Subtitle }, ESubtitleTiming::InternallyTimed);
		}
	}
}

void USubtitlesAudioSubsystem::NotifyActiveSoundDeleting(const FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (const UAssetUserData * Subtitle{ Sound->GetAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()) })
		{
			FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(*Subtitle);
		}
	}
}