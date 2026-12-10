// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DerivedDataBuildWorkerFunctionMap.h"

#include "Async/ManualResetEvent.h"
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "DerivedDataBuildAction.h"
#include "DerivedDataBuildWorker.h"
#include "DerivedDataRequest.h"
#include "DerivedDataRequestOwner.h"
#include "DerivedDataRequestTypes.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Logging/StructuredLog.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/StringBuilder.h"

#include <atomic>

namespace UE::DerivedData
{

DEFINE_LOG_CATEGORY_STATIC(LogDerivedDataBuildWorkerExecutor, Log, All);

/** An action that is waiting for a worker with its function to be added, or for no workers to be pending. */
class FBuildWorkerFunctionMap::FWaitRequest final : public FRequestBase
{
public:
	FWaitRequest(const FBuildAction& InAction, IRequestOwner& InOwner, FOnBuildWorkerFound&& InOnFound)
		: Action(InAction)
		, Owner(InOwner)
		, OnFound(MoveTemp(InOnFound))
		, StartCycles(FPlatformTime::Cycles64())
	{
	}

	void SetPriority(EPriority Priority) final
	{
	}

	void Cancel() final
	{
		if (TryClaim())
		{
			Complete(nullptr, EStatus::Canceled);
		}
		else
		{
			Wait();
		}
	}

	void Wait() final
	{
		CompleteEvent.Wait();
	}

	/** Releasing and canceling both claim the request, and only the one that claims it may complete it. */
	[[nodiscard]] bool TryClaim()
	{
		return !bClaimed.exchange(true, std::memory_order_acq_rel);
	}

	void Complete(const FBuildWorker* Worker, EStatus Status)
	{
		const TRefCountPtr<IRequest> Self = Owner.End(this, [this, Worker, Status] { OnFound(Worker, Status); });
		CompleteEvent.Notify();
	}

	[[nodiscard]] double GetWaitSeconds() const
	{
		return FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
	}

	const FBuildAction Action;

private:
	IRequestOwner& Owner;
	FOnBuildWorkerFound OnFound;
	FManualResetEvent CompleteEvent;
	uint64 StartCycles;
	std::atomic<bool> bClaimed = false;
};

FBuildWorkerFunctionMap::FBuildWorkerFunctionMap(FUtf8StringView InExecutorName)
	: ExecutorName(InExecutorName)
{
}

FBuildWorkerFunctionMap::~FBuildWorkerFunctionMap()
{
	ShutDown();
}

void FBuildWorkerFunctionMap::ShutDown()
{
	TArray<FReleasedWaiter> Released;
	FWaitStats Stats;
	{
		TUniqueLock Lock(FunctionWorkersMutex);
		bShutDown = true;
		bWorkersPending = false;
		EndPendingLocked(Released, Stats);
	}
	ReleaseWaiters(MoveTemp(Released));
	LogWaitStats(Stats);

	TArray<Tasks::FTask> TasksToWait;
	{
		TUniqueLock Lock(ReleaseTasksMutex);
		TasksToWait = MoveTemp(ReleaseTasks);
	}
	Tasks::Wait(TasksToWait);
}

void FBuildWorkerFunctionMap::AddWorker(TNotNull<const FBuildWorker*> Worker)
{
	TArray<FReleasedWaiter> Released;
	{
		TUniqueLock Lock(FunctionWorkersMutex);
		Worker->IterateFunctions([this, Worker, &Released](FUtf8StringView Name, const FGuid& Version)
		{
			FFunctionKey Key(FUtf8SharedString(Name), Version);
			for (auto It = Waiters.CreateKeyIterator(Key); It; ++It)
			{
				if (It.Value()->Action.GetBuildSystemVersion() == Worker->GetBuildSystemVersion())
				{
					if (It.Value()->TryClaim())
					{
						Released.Emplace(MoveTemp(It.Value()), Worker);
					}
					It.RemoveCurrent();
				}
			}
			FunctionWorkers.Emplace(MoveTemp(Key), Worker);
		});
		RecordReleasedLocked(Released);
	}
	ReleaseWaiters(MoveTemp(Released));
}

void FBuildWorkerFunctionMap::RemoveWorker(TNotNull<const FBuildWorker*> Worker)
{
	TUniqueLock Lock(FunctionWorkersMutex);
	Worker->IterateFunctions([this, Worker](FUtf8StringView Name, const FGuid& Version)
	{
		FunctionWorkers.Remove(MakeTuple(FUtf8SharedString(Name), Version), Worker);
	});
}

void FBuildWorkerFunctionMap::SetWorkersPending(bool bPending)
{
	TArray<FReleasedWaiter> Released;
	FWaitStats Stats;
	{
		TUniqueLock Lock(FunctionWorkersMutex);
		if (bShutDown || bWorkersPending == bPending)
		{
			return;
		}
		bWorkersPending = bPending;
		if (!bPending)
		{
			EndPendingLocked(Released, Stats);
		}
	}
	ReleaseWaiters(MoveTemp(Released));
	LogWaitStats(Stats);
}

void FBuildWorkerFunctionMap::FindWorker(const FBuildAction& Action, IRequestOwner& Owner, FOnBuildWorkerFound&& OnFound)
{
	const FFunctionKey Key(Action.GetFunction(), Action.GetFunctionVersion());
	const FBuildWorker* Worker = nullptr;
	bool bPending = false;
	{
		TSharedLock Lock(FunctionWorkersMutex);
		Worker = FindWorkerLocked(Key, Action.GetBuildSystemVersion());
		bPending = bWorkersPending;
	}

	TRefCountPtr<FWaitRequest> Waiter;
	if (!Worker && bPending)
	{
		TUniqueLock Lock(FunctionWorkersMutex);
		Worker = FindWorkerLocked(Key, Action.GetBuildSystemVersion());
		if (!Worker && bWorkersPending)
		{
			Waiter = new FWaitRequest(Action, Owner, MoveTemp(OnFound));
			Owner.Begin(Waiter.GetReference());
			Waiters.Emplace(Key, Waiter);
		}
	}

	if (Waiter)
	{
		if (Owner.IsCanceled() && Waiter->TryClaim())
		{
			Waiter->Complete(nullptr, EStatus::Canceled);
		}
		return;
	}

	if (!Worker)
	{
		LogMismatch(Action);
	}
	OnFound(Worker, Worker ? EStatus::Ok : EStatus::Error);
}

const FBuildWorker* FBuildWorkerFunctionMap::FindWorkerLocked(const FFunctionKey& Key, const FGuid& BuildSystemVersion) const
{
	for (auto It = FunctionWorkers.CreateConstKeyIterator(Key); It; ++It)
	{
		if (It.Value()->GetBuildSystemVersion() == BuildSystemVersion)
		{
			return It.Value();
		}
	}
	return nullptr;
}

void FBuildWorkerFunctionMap::EndPendingLocked(TArray<FReleasedWaiter>& OutReleased, FWaitStats& OutStats)
{
	for (TPair<FFunctionKey, TRefCountPtr<FWaitRequest>>& Pair : Waiters)
	{
		if (Pair.Value->TryClaim())
		{
			OutReleased.Emplace(MoveTemp(Pair.Value), nullptr);
		}
	}
	Waiters.Empty();
	RecordReleasedLocked(OutReleased);
	OutStats = WaitStats;
	WaitStats = {};
}

void FBuildWorkerFunctionMap::RecordReleasedLocked(TConstArrayView<FReleasedWaiter> Released)
{
	for (const FReleasedWaiter& Release : Released)
	{
		++WaitStats.Count;
		if (Release.Get<1>())
		{
			++WaitStats.WithWorkerCount;
		}
		WaitStats.MaxSeconds = FMath::Max(WaitStats.MaxSeconds, Release.Get<0>()->GetWaitSeconds());
	}
}

void FBuildWorkerFunctionMap::ReleaseWaiters(TArray<FReleasedWaiter>&& Released)
{
	if (Released.IsEmpty())
	{
		return;
	}

	// Each waiter has its own task because OnFound may build synchronously, as the local executor does.
	TArray<Tasks::FTask> NewTasks;
	NewTasks.Reserve(Released.Num());
	for (FReleasedWaiter& Release : Released)
	{
		NewTasks.Add(Tasks::Launch(TEXT("BuildWorkerFunctionMapRelease"),
			[this, Waiter = MoveTemp(Release.Get<0>()), Worker = Release.Get<1>()]
			{
				if (!Worker)
				{
					LogMismatch(Waiter->Action);
				}
				Waiter->Complete(Worker, Worker ? EStatus::Ok : EStatus::Error);
			}));
	}

	TUniqueLock Lock(ReleaseTasksMutex);
	ReleaseTasks.RemoveAllSwap([](const Tasks::FTask& Task) { return Task.IsCompleted(); });
	ReleaseTasks.Append(MoveTemp(NewTasks));
}

void FBuildWorkerFunctionMap::LogWaitStats(const FWaitStats& Stats) const
{
	UE_CLOGFMT(Stats.Count > 0, LogDerivedDataBuildWorkerExecutor, Display,
		"The {Executor} executor held {Count} builds for up to {Seconds:.2f} seconds while build workers were being registered. "
		"{WithWorkerCount} of them then had a worker.",
		*ExecutorName, Stats.Count, Stats.MaxSeconds, Stats.WithWorkerCount);
}

void FBuildWorkerFunctionMap::LogMismatch(const FBuildAction& Action) const
{
	FFunctionKey Key(Action.GetFunction(), Action.GetFunctionVersion());
	{
		TUniqueLock Lock(LoggedMismatchesMutex);
		if (LoggedMismatches.Contains(Key))
		{
			return;
		}
	}

	TUtf8StringBuilder<512> Workers;
	{
		TSharedLock Lock(FunctionWorkersMutex);
		for (const TPair<FFunctionKey, const FBuildWorker*>& FunctionWorker : FunctionWorkers)
		{
			if (FunctionWorker.Key.Get<0>() == Key.Get<0>())
			{
				const FBuildWorker& Worker = *FunctionWorker.Value;
				Workers << (Workers.Len() ? ANSITEXTVIEW("; ") : ANSITEXTVIEW("")) << Worker.GetName()
					<< ANSITEXTVIEW(" (") << Worker.GetHostPlatform() << ANSITEXTVIEW(") version ") << FunctionWorker.Key.Get<1>();
				if (Worker.GetBuildSystemVersion() != Action.GetBuildSystemVersion())
				{
					Workers << ANSITEXTVIEW(" with build system version ") << Worker.GetBuildSystemVersion();
				}
			}
		}
	}

	// A function that no worker has is not a mismatch.
	if (Workers.Len() == 0)
	{
		return;
	}

	bool bAlreadyLogged = false;
	{
		TUniqueLock Lock(LoggedMismatchesMutex);
		LoggedMismatches.Add(MoveTemp(Key), &bAlreadyLogged);
	}
	UE_CLOGFMT(!bAlreadyLogged, LogDerivedDataBuildWorkerExecutor, Display,
		"The {Executor} executor has no build worker for {Function} version {FunctionVersion} with build system version "
		"{BuildSystemVersion}. Workers with other versions of the function: {Workers}.",
		*ExecutorName, *Action.GetFunction(), Action.GetFunctionVersion(), Action.GetBuildSystemVersion(), Workers.ToView());
}

} // UE::DerivedData
