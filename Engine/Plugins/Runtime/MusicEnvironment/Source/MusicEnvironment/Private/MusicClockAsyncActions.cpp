// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MusicClockAsyncActions.h"

#include "Engine/World.h"
#include "MusicClockWorldSubsystem.h"
#include "MusicEnvironmentSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockAsyncActions)

void UMusicClockAsyncAction::Activate()
{
	Super::Activate();

	UMusicClockWorldSubsystem* MusicClockSubsystem = Subsystem.Get();
	if (!MusicClockSubsystem)
	{
		UE_LOGF(LogMusicEnvironment, Error, "%ls: the world context has no music clock subsystem.", *GetClass()->GetName());
		SetReadyToDestroy();
		return;
	}

	DeinitializeHandle = MusicClockSubsystem->OnDeinitialize.AddUObject(this, &UMusicClockAsyncAction::Cancel);
	MusicClockSubsystem->RunInBroadcastOrder([WeakThis = TWeakObjectPtr<UMusicClockAsyncAction>(this)]()
	{
		if (UMusicClockAsyncAction* Action = WeakThis.Get())
		{
			Action->FindOrStartListening();
		}
	});
}

void UMusicClockAsyncAction::Cancel()
{
	Finish();
	Super::Cancel();
}

void UMusicClockAsyncAction::SetSubsystemFromContext(const UObject* WorldContextObject)
{
	Subsystem = UMusicClockWorldSubsystem::Get(WorldContextObject);
	RegisterWithGameInstance(WorldContextObject);
}

void UMusicClockAsyncAction::HandleRegistryChanged()
{
	UMusicClockWorldSubsystem* MusicClockSubsystem = Subsystem.Get();
	if (MusicClockSubsystem && ShouldBroadcastDelegates() && ReportMatches(*MusicClockSubsystem))
	{
		FinishAndDestroy();
	}
}

bool UMusicClockAsyncAction::HasFinished() const
{
	return !Subsystem.IsValid();
}

void UMusicClockAsyncAction::FindOrStartListening()
{
	UMusicClockWorldSubsystem* MusicClockSubsystem = Subsystem.Get();
	// Null if cancelled before this ran.
	if (!MusicClockSubsystem)
	{
		return;
	}
	if (ReportMatches(*MusicClockSubsystem))
	{
		FinishAndDestroy();
		return;
	}
	if (HasFinished())
	{
		return;
	}
	if (!IsRegistered())
	{
		UE_LOGF(LogMusicEnvironment, Warning, "%ls: world '%ls' has no game instance to keep the action alive while it waits.", *GetClass()->GetName(), *GetNameSafe(MusicClockSubsystem->GetWorld()));
		FinishAndDestroy();
		return;
	}
	StartListening(*MusicClockSubsystem);
}

void UMusicClockAsyncAction::Finish()
{
	if (UMusicClockWorldSubsystem* MusicClockSubsystem = Subsystem.Get())
	{
		StopListening(*MusicClockSubsystem);
		MusicClockSubsystem->OnDeinitialize.Remove(DeinitializeHandle);
	}
	DeinitializeHandle.Reset();
	Subsystem.Reset();
}

void UMusicClockAsyncAction::FinishAndDestroy()
{
	Finish();
	SetReadyToDestroy();
}

UAsyncAction_WaitForMusicClocksMatchingTag* UAsyncAction_WaitForMusicClocksMatchingTag::WaitForMusicClocksMatchingTag(const UObject* WorldContextObject, FGameplayTag Tag, bool bExactMatch, bool bOnlyTriggerOnce)
{
	UAsyncAction_WaitForMusicClocksMatchingTag* Action = NewObject<UAsyncAction_WaitForMusicClocksMatchingTag>();
	Action->ListenTag = Tag;
	Action->bListenExactMatch = bExactMatch;
	Action->bListenOnlyOnce = bOnlyTriggerOnce;
	Action->SetSubsystemFromContext(WorldContextObject);
	return Action;
}

void UAsyncAction_WaitForMusicClocksMatchingTag::Activate()
{
	if (!ListenTag.IsValid())
	{
		UE_LOGF(LogMusicEnvironment, Error, "WaitForMusicClocksMatchingTag: the tag is invalid.");
		SetReadyToDestroy();
		return;
	}
	Super::Activate();
}

bool UAsyncAction_WaitForMusicClocksMatchingTag::ReportMatches(UMusicClockWorldSubsystem& InSubsystem)
{
	const TArray<FTaggedMusicClock> Matches = InSubsystem.FindClocksMatching(ListenTag, bListenExactMatch);

	// Forget removed tags so a clock registered under one again is reported again.
	ReportedClocks = ReportedClocks.FilterByPredicate([&Matches](const TPair<FGameplayTag, FObjectKey>& Reported)
	{
		return Matches.ContainsByPredicate([&Reported](const FTaggedMusicClock& Match) { return Match.Tag == Reported.Key; });
	});

	for (const FTaggedMusicClock& Match : Matches)
	{
		const FObjectKey ClockKey(Match.Clock.GetObject());
		if (ReportedClocks.FindRef(Match.Tag) == ClockKey)
		{
			continue;
		}
		ReportedClocks.Add(Match.Tag, ClockKey);
		Found.Broadcast(Match.Tag, Match.Clock);
		if (bListenOnlyOnce || HasFinished())
		{
			return true;
		}
	}
	return false;
}

void UAsyncAction_WaitForMusicClocksMatchingTag::StartListening(UMusicClockWorldSubsystem& InSubsystem)
{
	ClockChangedHandle = InSubsystem.OnTaggedClockChanged.AddUObject(this, &UAsyncAction_WaitForMusicClocksMatchingTag::HandleClockChanged);
}

void UAsyncAction_WaitForMusicClocksMatchingTag::StopListening(UMusicClockWorldSubsystem& InSubsystem)
{
	InSubsystem.OnTaggedClockChanged.Remove(ClockChangedHandle);
	ClockChangedHandle.Reset();
}

void UAsyncAction_WaitForMusicClocksMatchingTag::HandleClockChanged(const FGameplayTag& InTag, const TScriptInterface<IMusicEnvironmentClockSource>& InClock)
{
	// Removals too, so ReportMatches forgets the tag.
	if (bListenExactMatch ? InTag == ListenTag : InTag.MatchesTag(ListenTag))
	{
		HandleRegistryChanged();
	}
}

UAsyncAction_FindOrWaitForGlobalMusicClockAuthority* UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::FindOrWaitForGlobalMusicClockAuthority(const UObject* WorldContextObject)
{
	UAsyncAction_FindOrWaitForGlobalMusicClockAuthority* Action = NewObject<UAsyncAction_FindOrWaitForGlobalMusicClockAuthority>();
	Action->SetSubsystemFromContext(WorldContextObject);
	return Action;
}

bool UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::ReportMatches(UMusicClockWorldSubsystem& InSubsystem)
{
	const TScriptInterface<IMusicEnvironmentClockSource> Authority = InSubsystem.GetGlobalMusicClockAuthority();
	if (!Authority)
	{
		return false;
	}
	Found.Broadcast(Authority);
	return true;
}

void UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::StartListening(UMusicClockWorldSubsystem& InSubsystem)
{
	AuthorityChangedHandle = InSubsystem.OnAuthorityChanged.AddUObject(this, &UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::HandleAuthorityChanged);
}

void UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::StopListening(UMusicClockWorldSubsystem& InSubsystem)
{
	InSubsystem.OnAuthorityChanged.Remove(AuthorityChangedHandle);
	AuthorityChangedHandle.Reset();
}

void UAsyncAction_FindOrWaitForGlobalMusicClockAuthority::HandleAuthorityChanged(const TScriptInterface<IMusicEnvironmentClockSource>& InClock)
{
	if (InClock)
	{
		HandleRegistryChanged();
	}
}
