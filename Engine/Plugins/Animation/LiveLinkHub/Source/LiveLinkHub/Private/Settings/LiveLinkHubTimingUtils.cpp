// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/LiveLinkHubTimingUtils.h"

#include "LiveLinkHub.h"
#include "LiveLinkHubTimeAndSyncSettings.h"
#include "Clients/LiveLinkHubProvider.h"
#include "Profile/IMediaProfileManager.h"
#include "Profile/MediaProfile.h"

TOptional<ELiveLinkTimecodeProviderEvaluationType> UE::LiveLinkHubTimingUtils::Private::PlaybackEvaluationOverride;

FLiveLinkHubTimecodeSettings UE::LiveLinkHubTimingUtils::Private::GetTimecodeSettingsFromActiveProfile()
{
	UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!Profile)
	{
		return FLiveLinkHubTimecodeSettings();
	}

	FLiveLinkHubTimecodeSettings Settings = FLiveLinkHubTimecodeSettings::FromTimecodeProvider(Profile->GetTimecodeProvider());

	if (PlaybackEvaluationOverride.IsSet())
	{
		Settings.OverrideEvaluationType = PlaybackEvaluationOverride;
	}

	return Settings;
}

FLiveLinkHubCustomTimeStepSettings UE::LiveLinkHubTimingUtils::Private::GetCustomTimeStepSettingsFromActiveProfile()
{
	UMediaProfile* Profile = IMediaProfileManager::Get().GetCurrentMediaProfile();
	if (!Profile)
	{
		FLiveLinkHubCustomTimeStepSettings Settings;
		Settings.Kind = ELiveLinkHubCustomTimeStepKind::Reset;
		Settings.bResetCustomTimeStep = true;
		return Settings;
	}

	return FLiveLinkHubCustomTimeStepSettings::FromCustomTimeStep(Profile->GetCustomTimeStep());
}


void UE::LiveLinkHubTimingUtils::Private::BroadcastCurrentSettings()
{
	if (FLiveLinkHub::Get())
	{
		if (const TSharedPtr<FLiveLinkHubProvider> LiveLinkProvider = FLiveLinkHub::Get()->GetLiveLinkProvider())
		{
			if (const ULiveLinkHubTimeAndSyncSettings* Settings = GetDefault<ULiveLinkHubTimeAndSyncSettings>())
			{
				if (Settings->bUseLiveLinkHubAsTimecodeSource)
				{
					LiveLinkProvider->UpdateTimecodeSettings(GetTimecodeSettingsFromActiveProfile());
				}
				if (Settings->bUseLiveLinkHubAsCustomTimeStepSource)
				{
					LiveLinkProvider->UpdateCustomTimeStepSettings(GetCustomTimeStepSettingsFromActiveProfile());
				}
			}
		}
	}
}
