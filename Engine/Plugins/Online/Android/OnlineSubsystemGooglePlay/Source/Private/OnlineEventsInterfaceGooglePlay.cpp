// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OnlineEventsInterfaceGooglePlay.h"
#include "AndroidRuntimeSettings.h"
#include "OnlineAsyncTaskGooglePlayQueryEvents.h"
#include "OnlineIdentityInterfaceGooglePlay.h"
#include "OnlineSubsystemGooglePlay.h"

FOnlineEventsGooglePlay::FOnlineEventsGooglePlay(FOnlineSubsystemGooglePlay* InSubsystem)
	: Subsystem(InSubsystem)
{
}

TOptional<FString> FOnlineEventsGooglePlay::GetGoogleEventIdFromUnrealEventName(const UAndroidRuntimeSettings* Settings, const FString& EventName)
{
	for (const FGooglePlayEventMapping& Mapping : Settings->EventMap)
	{
		if (Mapping.Name == EventName)
		{
			return Mapping.EventID;
		}
	}
	return NullOpt;
}

TOptional<FString> FOnlineEventsGooglePlay::GetUnrealEventNameFromGoogleEventId(const UAndroidRuntimeSettings* Settings, const FString& GoogleEventId)
{
	for (const FGooglePlayEventMapping& Mapping : Settings->EventMap)
	{
		if (Mapping.EventID == GoogleEventId)
		{
			return Mapping.Name;
		}
	}
	return NullOpt;
}

bool FOnlineEventsGooglePlay::IsLocalPlayer(const FUniqueNetId& PlayerId) const
{
	if (!PlayerId.IsValid())
	{
		return false;
	}
	FOnlineIdentityGooglePlayPtr IdentityInt = Subsystem->GetIdentityGooglePlay();
	FUniqueNetIdPtr LocalPlayerNetId = IdentityInt->GetUniquePlayerId(0);
	return LocalPlayerNetId ? *LocalPlayerNetId == PlayerId : false;
}

bool FOnlineEventsGooglePlay::TriggerEvent(const FUniqueNetId& PlayerId, const TCHAR* EventName, const FOnlineEventParms& Parms)
{
	if (!IsLocalPlayer(PlayerId))
	{
		UE_LOG_ONLINE_EVENTS(Warning, TEXT("TriggerEvent failed: not the local player or the local player is not signed in"));
		return false;
	}

	const UAndroidRuntimeSettings* Settings = GetDefault<UAndroidRuntimeSettings>();
	const TOptional<FString> GoogleEventId = GetGoogleEventIdFromUnrealEventName(Settings, EventName);
	if (!GoogleEventId.IsSet())
	{
		UE_LOG_ONLINE_EVENTS(Warning, TEXT("TriggerEvent: no Google Play event id mapped for event '%s' (add it to AndroidRuntimeSettings EventMap)"), EventName);
		return false;
	}

	// Play Games events are simple counters. Use the optional "IncrementAmount" int param, defaulting to 1.
	int32 IncrementAmount = 1;
	if (const FVariantData* AmountParm = Parms.Find(FString(TEXT("IncrementAmount"))))
	{
		AmountParm->GetValue(IncrementAmount);
	}

	return Subsystem->GetGooglePlayGamesWrapper().IncrementEvent(GoogleEventId.GetValue(), IncrementAmount);
}

void FOnlineEventsGooglePlay::SetPlayerSessionId(const FUniqueNetId& PlayerId, const FGuid& PlayerSessionId)
{
	// Player session ids are an Xbox concept; Google Play does not use them.
}

void FOnlineEventsGooglePlay::QueryEvents(const FUniqueNetId& PlayerId, const FOnQueryEventsGooglePlayCompleteDelegate& Delegate)
{
	if (!IsLocalPlayer(PlayerId))
	{
		UE_LOG_ONLINE_EVENTS(Warning, TEXT("QueryEvents failed: not the local player or the local player is not signed in"));
		Delegate.ExecuteIfBound(PlayerId, false);
		return;
	}

	Subsystem->QueueAsyncTask(new FOnlineAsyncTaskGooglePlayQueryEvents(Subsystem, PlayerId.AsShared(), Delegate));
}

EOnlineCachedResult::Type FOnlineEventsGooglePlay::GetCachedEvents(const FUniqueNetId& PlayerId, TArray<FOnlineEventGooglePlay>& OutEvents)
{
	if (!IsLocalPlayer(PlayerId))
	{
		UE_LOG_ONLINE_EVENTS(Warning, TEXT("GetCachedEvents failed: not the local player or the local player is not signed in"));
		return EOnlineCachedResult::NotFound;
	}

	OutEvents.Empty();

	if (CachedEvents.IsEmpty())
	{
		return EOnlineCachedResult::NotFound;
	}

	OutEvents = CachedEvents;
	return EOnlineCachedResult::Success;
}

void FOnlineEventsGooglePlay::UpdateCache(TArray<FOnlineEventGooglePlay>&& Results)
{
	CachedEvents = MoveTemp(Results);

	// Back-fill the Unreal event name for events the game has mapped, so callers can correlate the read-back
	// with the names they passed to TriggerEvent. Unmapped events are retained with an empty UnrealName.
	const UAndroidRuntimeSettings* Settings = GetDefault<UAndroidRuntimeSettings>();
	for (FOnlineEventGooglePlay& Event : CachedEvents)
	{
		if (TOptional<FString> UnrealName = GetUnrealEventNameFromGoogleEventId(Settings, Event.EventId))
		{
			Event.UnrealName = MoveTemp(*UnrealName);
		}
	}
}

void FOnlineEventsGooglePlay::ClearCache()
{
	CachedEvents.Empty();
}
