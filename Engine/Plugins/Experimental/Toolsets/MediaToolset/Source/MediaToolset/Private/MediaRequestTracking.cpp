// Copyright Epic Games, Inc. All Rights Reserved.

#include "MediaToolsetInternal.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"

DEFINE_LOG_CATEGORY(LogMediaToolset);

namespace UE::MediaToolset::Private
{
	static bool bAcceptingRequests = false;
	static TArray<TSharedRef<FMediaRequest>> ActiveRequests;
	static FTSTicker::FDelegateHandle TickerHandle;

	// Threads this module's requests own and have not yet joined, counted apart from the request
	// list so that "nothing of ours is still running" can be answered without trusting a request
	// to still be in that list. A request that owns no thread has nothing to register here.
	static int32 UnjoinedWorkerThreads = 0;

	// Ticks only this module's requests, so a drain during module shutdown cannot re-enter
	// unrelated ticker delegates.
	static void TickRequests()
	{
		check(IsInGameThread());
		// Copied rather than iterated in place because a completion listener can mutate
		// ActiveRequests, and because the copy's reference is what keeps a request alive while its
		// own call is still on the stack: a listener that unlists it must not be able to free it
		// underneath the frame that published its result.
		const TArray<TSharedRef<FMediaRequest>> Requests = ActiveRequests;
		for (const TSharedRef<FMediaRequest>& Pending : Requests)
		{
			if (!Pending->Tick())
			{
				ActiveRequests.RemoveSingleSwap(Pending);
			}
		}
	}

	bool CanTouchResultObject()
	{
		check(IsInGameThread());
		return !IsEngineExitRequested() && !GExitPurge;
	}

	void InitializeRequests()
	{
		check(IsInGameThread());
		check(ActiveRequests.IsEmpty());
		check(!TickerHandle.IsValid());
		check(UnjoinedWorkerThreads == 0);
		bAcceptingRequests = true;
	}

	void NoteWorkerThreadStarted()
	{
		check(IsInGameThread());
		++UnjoinedWorkerThreads;
	}

	void NoteWorkerThreadJoined()
	{
		check(IsInGameThread());
		check(UnjoinedWorkerThreads > 0);
		--UnjoinedWorkerThreads;
	}

	bool IsAcceptingRequests()
	{
		check(IsInGameThread());
		return bAcceptingRequests;
	}

	void AddRequest(const TSharedRef<FMediaRequest>& Request)
	{
		check(IsInGameThread() && bAcceptingRequests);
		ActiveRequests.Add(Request);
		if (!TickerHandle.IsValid())
		{
			TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
			{
				TickRequests();
				if (ActiveRequests.IsEmpty())
				{
					TickerHandle.Reset();
					return false;
				}
				return true;
			}));
		}
	}

	void ShutdownRequests()
	{
		check(IsInGameThread());
		bAcceptingRequests = false;
		constexpr double ShutdownDrainSeconds = 5.0;
		if (!DrainRequests(ShutdownDrainSeconds))
		{
			// The drain gave up, and the fallback join below is unbounded, so an editor hanging on
			// exit has to arrive with this already in the log.
			UE_LOGF(LogMediaToolset, Warning, "Media work did not stop within %.1f seconds; joining %d request(s) directly.", ShutdownDrainSeconds, ActiveRequests.Num());
			// Drain() waits on each request's thread or task and settles it under the engine-exit
			// guard. Never unloading this DLL with live work inside it is the guarantee that
			// matters, and joining provides it without crashing.
			FTSTicker::RemoveTicker(TickerHandle);
			TickerHandle.Reset();
			TArray<TSharedRef<FMediaRequest>> Requests = MoveTemp(ActiveRequests);
			for (const TSharedRef<FMediaRequest>& Request : Requests)
			{
				Request->Cancel();
			}
			for (const TSharedRef<FMediaRequest>& Request : Requests)
			{
				Request->Drain();
			}
		}
		check(AreRequestsIdle());
	}

	bool AreRequestsIdle()
	{
		check(IsInGameThread());
		return ActiveRequests.IsEmpty() && !TickerHandle.IsValid() && UnjoinedWorkerThreads == 0;
	}

	void RequestCancellationOfAllRequests()
	{
		check(IsInGameThread());
		// Copied so the loop neither invalidates nor drops its subject, whatever an implementation
		// of Cancel() chooses to do while it runs.
		const TArray<TSharedRef<FMediaRequest>> Requests = ActiveRequests;
		for (const TSharedRef<FMediaRequest>& Request : Requests)
		{
			Request->Cancel();
		}
	}

	bool DrainRequests(double TimeoutSeconds)
	{
		check(IsInGameThread());
		check(!bAcceptingRequests);
		RequestCancellationOfAllRequests();
		const double DeadlineSeconds = FPlatformTime::Seconds() + TimeoutSeconds;
		for (;;)
		{
			if (AreRequestsIdle())
			{
				return true;
			}
			TickRequests();
			if (ActiveRequests.IsEmpty())
			{
				// The ticker callback that normally releases this is not the one running, and may
				// be the one this drain is nested inside. FTSTicker drops an element removed during
				// its own execution whatever that element goes on to return, so either way this
				// leaves exactly one registration behind for TickerHandle to account for.
				FTSTicker::RemoveTicker(TickerHandle);
				TickerHandle.Reset();
			}
			if (AreRequestsIdle())
			{
				return true;
			}
			if (FPlatformTime::Seconds() >= DeadlineSeconds)
			{
				return false;
			}
			FPlatformProcess::SleepNoStats(0.001f);
		}
	}
#if WITH_DEV_AUTOMATION_TESTS
	bool DrainRequestsForTesting(double TimeoutSeconds)
	{
		check(IsInGameThread());
		bAcceptingRequests = false;
		const bool bDrained = DrainRequests(TimeoutSeconds);
		bAcceptingRequests = bDrained;
		return bDrained;
	}
#endif
}
