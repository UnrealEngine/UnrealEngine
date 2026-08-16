// Copyright Epic Games, Inc. All Rights Reserved.

#include "JOULECore/Public/Viz/JouleVizCapture.h"
#include "Async/Async.h"

JOULE::FJouleVizHistory& JOULE::FJouleVizHistory::Get()
{
	static FJouleVizHistory Instance;
	return Instance;
}

void JOULE::FJouleVizHistory::Add(TSharedPtr<FJouleVizCapture> Capture)
{
	{
		FScopeLock Lock(&Cs);
		Captures.Add(Capture);
		while (Captures.Num() > MaxHistory)
		{
			Captures.RemoveAt(0);
		}
	}

	BroadcastChangedOnGameThread();
}

void JOULE::FJouleVizHistory::Clear()
{
	{
		FScopeLock Lock(&Cs);
		Captures.Reset();
	}

	BroadcastChangedOnGameThread();
}

void JOULE::FJouleVizHistory::BroadcastChangedOnGameThread()
{
	if (IsInGameThread())
	{
		OnChanged.Broadcast();
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, [this]()
		{
			OnChanged.Broadcast();
		});
	}
}
