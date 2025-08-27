// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubtitlesAudioSubsystem.h"

#include "ActiveSound.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubtitlesAudioSubsystem)

void USubtitlesAudioSubsystem::NotifyActiveSoundCreated(FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (Sound->HasAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()))
		{
			for (const TObjectPtr<UAssetUserData>& UserData: Sound->AssetUserData)
			{
				check(IsValid(UserData));
				if (const USubtitleAssetUserData* Subtitle = Cast<USubtitleAssetUserData>(UserData.Get()))
				{
					const bool bUseDurationProperty = (Subtitle->SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
					FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ *Subtitle }, bUseDurationProperty ? ESubtitleTiming::InternallyTimed : ESubtitleTiming::ExternallyTimed);
				}
			}
		}
	}
}

void USubtitlesAudioSubsystem::NotifyActiveSoundDeleting(const FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (Sound->HasAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()))
		{
			for (const TObjectPtr<UAssetUserData>& UserData : Sound->AssetUserData)
			{
				check(IsValid(UserData));
				if (const USubtitleAssetUserData* Subtitle = Cast<USubtitleAssetUserData>(UserData.Get()))
				{
					if (Subtitle->SubtitleDurationType == ESubtitleDurationType::UseSoundDuration)
					{
						FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(*Subtitle);
					}
				}
			}
		}
	}
}
