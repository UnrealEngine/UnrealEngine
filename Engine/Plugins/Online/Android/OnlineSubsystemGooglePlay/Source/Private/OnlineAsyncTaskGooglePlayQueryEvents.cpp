// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnlineAsyncTaskGooglePlayQueryEvents.h"
#include "OnlineSubsystemGooglePlay.h"
#include "OnlineEventsInterfaceGooglePlay.h"

FOnlineAsyncTaskGooglePlayQueryEvents::FOnlineAsyncTaskGooglePlayQueryEvents(
	FOnlineSubsystemGooglePlay* InSubsystem,
	const FUniqueNetIdPtr& InPlayerId,
	const FOnQueryEventsGooglePlayCompleteDelegate& InDelegate)
	: FOnlineAsyncTaskBasic(InSubsystem)
	, PlayerId(InPlayerId)
	, Delegate(InDelegate)
{
}

void FOnlineAsyncTaskGooglePlayQueryEvents::SetEventsData(TArray<FOnlineEventGooglePlay>&& InEventsData)
{
	EventsData = MoveTemp(InEventsData);
}

void FOnlineAsyncTaskGooglePlayQueryEvents::Tick()
{
	if (!bStarted)
	{
		bStarted = true;
		bWasSuccessful = Subsystem->GetGooglePlayGamesWrapper().QueryEvents(this);
		bIsComplete = !bWasSuccessful;
	}
}

void FOnlineAsyncTaskGooglePlayQueryEvents::Finalize()
{
	FOnlineEventsGooglePlayPtr EventsInt = Subsystem->GetEventsGooglePlay();

	if (bWasSuccessful)
	{
		EventsInt->UpdateCache(MoveTemp(EventsData));
	}
	else
	{
		EventsInt->ClearCache();
	}
}

void FOnlineAsyncTaskGooglePlayQueryEvents::TriggerDelegates()
{
	Delegate.ExecuteIfBound(*PlayerId, bWasSuccessful);
}
