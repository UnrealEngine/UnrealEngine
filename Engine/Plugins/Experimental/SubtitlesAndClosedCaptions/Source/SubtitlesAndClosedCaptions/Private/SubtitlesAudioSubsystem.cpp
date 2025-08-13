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
			if (const USubtitleAssetUserData* SubtitleAsset = CastChecked<USubtitleAssetUserData>(Subtitle))	// Should never fail since Subtitle would only be valid if there's userdata of that class.
			{
				const bool bUseDurationProperty = (SubtitleAsset->SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
				FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ *Subtitle }, bUseDurationProperty ? ESubtitleTiming::InternallyTimed : ESubtitleTiming::ExternallyTimed);
			}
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
			if (const USubtitleAssetUserData* SubtitleAsset = CastChecked<USubtitleAssetUserData>(Subtitle))	// Should never fail since Subtitle would only be valid if there's userdata of that class.
			{
				if (SubtitleAsset->SubtitleDurationType == ESubtitleDurationType::UseSoundDuration)
				{
					FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(*Subtitle);
				}
			}
		}
	}
}