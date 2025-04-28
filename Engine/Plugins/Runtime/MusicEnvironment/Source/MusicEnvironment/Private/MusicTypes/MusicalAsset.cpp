// Copyright Epic Games, Inc. All Rights Reserved.

#include "MusicTypes/MusicalAsset.h"
#include "MusicTypes/MusicHandle.h"


TScriptInterface<IMusicHandle> IMusicalAsset::PrepareToPlay(UObject* PlaybackContext, UAudioComponent* OnComponent,
	float FromSeconds, bool BecomeAuthoritativeClock, const FGameplayTag RegisterAsTaggedClock, bool IsAudition)
{
	TScriptInterface<IMusicHandle> Handle = PrepareToPlay_Internal(PlaybackContext, OnComponent, FromSeconds, IsAudition);
	if (Handle)
	{
		if (BecomeAuthoritativeClock)
		{
			Handle->BecomeGlobalMusicClockAuthority();
		}

		if (RegisterAsTaggedClock.IsValid())
		{
			Handle->RegisterAsTaggedClock(RegisterAsTaggedClock);
		}
	}
	return Handle;
}

TScriptInterface<IMusicHandle> IMusicalAsset::Play(UObject* PlaybackContext, UAudioComponent* OnComponent,
	float FromSeconds, bool BecomeAuthoritativeClock, const FGameplayTag RegisterAsTaggedClock, bool IsAudition)
{
	TScriptInterface<IMusicHandle> Handle = Play_Internal(PlaybackContext, OnComponent, FromSeconds, IsAudition);
	if (Handle)
	{
		if (BecomeAuthoritativeClock)
		{
			Handle->BecomeGlobalMusicClockAuthority();
		}

		if (RegisterAsTaggedClock.IsValid())
		{
			Handle->RegisterAsTaggedClock(RegisterAsTaggedClock);
		}
	}
	return Handle;
}