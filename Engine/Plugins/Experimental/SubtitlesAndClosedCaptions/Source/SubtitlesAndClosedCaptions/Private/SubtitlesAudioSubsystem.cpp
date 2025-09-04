// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubtitlesAudioSubsystem.h"

#include "ActiveSound.h"
#include "Sound/DialogueSoundWaveProxy.h"
#include "Subtitles/SubtitlesAndClosedCaptionsDelegates.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubtitlesAudioSubsystem)

void USubtitlesAudioSubsystem::NotifyActiveSoundCreated(FActiveSound& ActiveSound)
{
	USoundBase* Sound = ActiveSound.GetSound();

	if (IsValid(Sound))
	{
		if (Sound->HasAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()))
		{
			const USubtitleAssetUserData* Subtitles = CastChecked<USubtitleAssetUserData>(Sound->GetAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()));
			for (const FSubtitleAssetData& Subtitle : Subtitles->Subtitles)
			{
				const bool bUseDurationProperty = (Subtitle.SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
				FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ Subtitle }, bUseDurationProperty ? ESubtitleTiming::InternallyTimed : ESubtitleTiming::ExternallyTimed);
			}
		}

		// Also check for DialogueWaves with localized text
		if (ActiveSound.bHandleSubtitles)
		{
			const UDialogueSoundWaveProxy* DialogueWave = Cast<UDialogueSoundWaveProxy>(ActiveSound.GetSound());
			if (IsValid(DialogueWave))
			{
				FSubtitleAssetData SubtitleCue;
				SubtitleCue.Text = DialogueWave->GetSubtitleText();
				SubtitleCue.Priority = ActiveSound.SubtitlePriority;
				SubtitleCue.Duration = DialogueWave->GetDuration();
				SubtitleCue.StartOffset = ActiveSound.RequestedStartTime;

				FSubtitlesAndClosedCaptionsDelegates::QueueSubtitle.ExecuteIfBound(FQueueSubtitleParameters{ SubtitleCue }, ESubtitleTiming::InternallyTimed);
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
			if (Sound->HasAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()))
			{
				const USubtitleAssetUserData* Subtitles = CastChecked<USubtitleAssetUserData>(Sound->GetAssetUserDataOfClass(USubtitleAssetUserData::StaticClass()));
				for (const FSubtitleAssetData& Subtitle : Subtitles->Subtitles)
				{
					const bool bUseDurationProperty = (Subtitle.SubtitleDurationType == ESubtitleDurationType::UseDurationProperty);
					if (!bUseDurationProperty)
					{
						FSubtitlesAndClosedCaptionsDelegates::StopSubtitle.ExecuteIfBound(Subtitle);
					}
				}
			}
		}
	}
}
