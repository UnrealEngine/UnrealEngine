// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Provenance/Signing/SigningTaskTracker.h"

namespace UE::AssetProvenance
{
FSigningTaskTracker::~FSigningTaskTracker()
{
	check(IsInGameThread());

	// Workers never wait for the game thread, so this wait cannot deadlock.
	for (FPendingTask& PendingTask : Pending)
	{
		PendingTask.Task.Wait();
		PendingTask.DiscardResult();
	}
}

void FSigningTaskTracker::PollCompletion()
{
	check(IsInGameThread());

	// Collected before any callback runs, so a callback that tracks a new task does not change Pending during the walk.
	TArray<TUniqueFunction<void()>> Completed;
	Pending.RemoveAll([&Completed](FPendingTask& InPending)
	{
		if (!InPending.Task.IsCompleted())
		{
			return false;
		}

		Completed.Add(MoveTemp(InPending.OnCompleted));
		return true;
	});

	for (TUniqueFunction<void()>& OnCompleted : Completed)
	{
		OnCompleted();
	}
}

void FSigningTaskTracker::WaitAndCallBack()
{
	check(IsInGameThread());

	for (const FPendingTask& PendingTask : Pending)
	{
		PendingTask.Task.Wait();
	}
	PollCompletion();
}
}
