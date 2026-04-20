// Copyright Epic Games, Inc. All Rights Reserved.

#include "Settings/LiveLinkHubTimingUtils.h"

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
