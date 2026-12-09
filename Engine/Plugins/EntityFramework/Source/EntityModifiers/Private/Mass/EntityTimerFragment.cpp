// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/EntityTimerFragment.h"

#include "IEntityTimerInterface.h"
#include "Mass/ExecutionContext.h"
#include "Verse.h"
#include "Mass/EntityTimerProcessor.h"


FEntityTimerFragment::FEntityTimerFragment(TNotNull<IEntityTimerInterface*> InTimer, double InLifetime, FName InEventName)
	: Timer(InTimer)
{
	check(IsInGameThread());
	PreviousClockTime = UEntityTimerProcessor::GetClockTime(Cast<UObject>(InTimer)->GetWorld());
	AddOrUpdateEvent(InEventName, InLifetime);
}

void FEntityTimerFragment::Play()
{
	State = EState::Playing;
}

void FEntityTimerFragment::Pause()
{
	State = EState::Paused;
}

void FEntityTimerFragment::Stop()
{
	State = EState::Paused;
	CurrentTime = 0.0;
}

void FEntityTimerFragment::AddOrUpdateEvent(FName InEventName, double InTimeOffsetFromStart)
{
	// Replace by name
	for (FEvent& Event : Events)
	{
		if (Event.EventName == InEventName)
		{
			Event.Time = InTimeOffsetFromStart;
			return;
		}
	}

	// No existing - add new
	check(EventCount < MaxEvents);

	FEvent& Event = Events[EventCount];
	EventCount++;
	Event.EventName = InEventName;
	Event.Time = InTimeOffsetFromStart;
}