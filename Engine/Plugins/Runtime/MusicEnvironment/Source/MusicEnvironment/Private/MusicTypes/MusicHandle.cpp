// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MusicTypes/MusicHandle.h"
#include "MusicClockWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicHandle)

void IMusicHandle::Stop()
{
	RelinquishGlobalMusicClockAuthority();
	UnregisterAsTaggedClock();
	Stop_Internal();
}

void IMusicHandle::Kill()
{
	RelinquishGlobalMusicClockAuthority();
	UnregisterAsTaggedClock();
	Kill_Internal();
}

void IMusicHandle::BranchOnTransportState(EMusicHanldeTransportState& Branches) const
{
	Branches = GetTransportState();
}

void IMusicHandle::GetCurrentBarBeat(float& Bar, float& BeatInBar, EMusicHanldeClockValidity& Branches)
{
	TScriptInterface<IMusicEnvironmentClockSource> MusicClockSource = GetMusicClockSource();
	if (MusicClockSource)
	{
		MusicClockSource->GetCurrentBarBeat(Bar, BeatInBar);
		Branches = EMusicHanldeClockValidity::ClockValid;
	}
	else
	{
		Bar = 0.0f;
		BeatInBar = 0.0f;
		Branches = EMusicHanldeClockValidity::ClockInvalid;
	}
}

void IMusicHandle::BecomeGlobalMusicClockAuthority()
{
	const TScriptInterface<IMusicEnvironmentClockSource> MusicClockSource = GetMusicClockSource();
	UMusicClockWorldSubsystem* ClockSubsystem = UMusicClockWorldSubsystem::Get(MusicClockSource.GetObject());
	if (!ClockSubsystem)
	{
		return;
	}
	// Set before pushing; an authority handler may relinquish.
	const bool bWasOnStack = IsOnGlobalClockAuthorityStack;
	IsOnGlobalClockAuthorityStack = true;
	if (!ClockSubsystem->PushGlobalMusicClockAuthority(MusicClockSource))
	{
		IsOnGlobalClockAuthorityStack = bWasOnStack;
	}
}

void IMusicHandle::RelinquishGlobalMusicClockAuthority()
{
	if (IsOnGlobalClockAuthorityStack)
	{
		IsOnGlobalClockAuthorityStack = false;
		const TScriptInterface<IMusicEnvironmentClockSource> MusicClockSource = GetMusicClockSource();
		if (UMusicClockWorldSubsystem* ClockSubsystem = UMusicClockWorldSubsystem::Get(MusicClockSource.GetObject()))
		{
			ClockSubsystem->RemoveGlobalClockAuthority(MusicClockSource);
		}
	}
}

void IMusicHandle::RegisterAsTaggedClock(const FGameplayTag& RegisterAsTagged)
{
	if (!RegisterAsTagged.IsValid())
	{
		return;
	}
	const TScriptInterface<IMusicEnvironmentClockSource> MusicClockSource = GetMusicClockSource();
	UMusicClockWorldSubsystem* ClockSubsystem = UMusicClockWorldSubsystem::Get(MusicClockSource.GetObject());
	if (!ClockSubsystem)
	{
		return;
	}
	// Recorded before adding; an Added handler may unregister.
	const bool bWasRegistered = RegisteredToTags.HasTagExact(RegisterAsTagged);
	RegisteredToTags.AddTag(RegisterAsTagged);
	if (!ClockSubsystem->AddTaggedClock(RegisterAsTagged, MusicClockSource) && !bWasRegistered)
	{
		RegisteredToTags.RemoveTag(RegisterAsTagged);
	}
}

void IMusicHandle::UnregisterAsTaggedClock(const FGameplayTag& RegisterAsTagged)
{
	const TScriptInterface<IMusicEnvironmentClockSource> MusicClockSource = GetMusicClockSource();
	UMusicClockWorldSubsystem* ClockSubsystem = UMusicClockWorldSubsystem::Get(MusicClockSource.GetObject());
	if (!RegisterAsTagged.IsValid())
	{
		// remove all registrations...
		RegisteredToTags.Reset();
		if (ClockSubsystem)
		{
			ClockSubsystem->RemoveTaggedClock(MusicClockSource);
		}
	}
	else if (RegisteredToTags.HasTagExact(RegisterAsTagged))
	{
		RegisteredToTags.RemoveTag(RegisterAsTagged);
		// Tag may since hold another clock.
		const TArray<FTaggedMusicClock> Registered = ClockSubsystem ? ClockSubsystem->FindClocksMatching(RegisterAsTagged) : TArray<FTaggedMusicClock>();
		if (!Registered.IsEmpty() && Registered[0].Clock.GetObject() == MusicClockSource.GetObject())
		{
			ClockSubsystem->RemoveClockWithTag(RegisterAsTagged);
		}
	}
}

void UMusicHandleBlueprintHelpers::BranchOnTransportState(TScriptInterface<IMusicHandle> Handle, EMusicHanldeTransportState& Branches)
{
	Branches = UMusicHandleBlueprintHelpers::GetTransportState(Handle);
}

EMusicHanldeTransportState UMusicHandleBlueprintHelpers::GetTransportState(TScriptInterface<IMusicHandle> Handle)
{
	if (!Handle)
	{
		return EMusicHanldeTransportState::Stale;
	}
	return Handle->GetTransportState();
}
