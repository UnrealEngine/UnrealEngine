// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Async/SharedMutex.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/SharedString.h"
#include "Misc/Guid.h"
#include "Misc/NotNull.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/Tuple.h"

namespace UE::DerivedData { class FBuildAction; }
namespace UE::DerivedData { class FBuildWorker; }
namespace UE::DerivedData { class IRequestOwner; }
namespace UE::DerivedData { enum class EStatus : uint8; }

namespace UE::DerivedData
{

using FOnBuildWorkerFound = TUniqueFunction<void (const FBuildWorker* Worker, EStatus Status)>;

/** Maps each build function version to the workers that have it, for a build worker executor. */
class FBuildWorkerFunctionMap
{
public:
	/** ExecutorName identifies the executor in the log. */
	explicit FBuildWorkerFunctionMap(FUtf8StringView ExecutorName);
	~FBuildWorkerFunctionMap();

	FBuildWorkerFunctionMap(const FBuildWorkerFunctionMap&) = delete;
	FBuildWorkerFunctionMap& operator=(const FBuildWorkerFunctionMap&) = delete;

	void AddWorker(TNotNull<const FBuildWorker*> Worker);
	void RemoveWorker(TNotNull<const FBuildWorker*> Worker);

	/** Sets whether workers are pending. Ending the pending state releases every waiting action without a worker. */
	void SetWorkersPending(bool bPending);

	/**
	 * Finds a worker with the function version and build system version of the action and passes it to OnFound.
	 *
	 * OnFound is called before this returns, unless the action waits for pending workers.
	 * A waiting action is a request in the owner and calls OnFound from a task once the worker (or null) has resolved.
	 */
	void FindWorker(const FBuildAction& Action, IRequestOwner& Owner, FOnBuildWorkerFound&& OnFound);

	/** Releases every waiting action and returns after OnFound has returned for every released action. */
	void ShutDown();

private:
	class FWaitRequest;
	using FFunctionKey = TTuple<FUtf8SharedString, FGuid>;
	using FReleasedWaiter = TTuple<TRefCountPtr<FWaitRequest>, const FBuildWorker*>;

	/** Actions that waited for a worker during one period of pending workers. */
	struct FWaitStats
	{
		int32 Count = 0;
		int32 WithWorkerCount = 0;
		double MaxSeconds = 0.0;
	};

	[[nodiscard]] const FBuildWorker* FindWorkerLocked(const FFunctionKey& Key, const FGuid& BuildSystemVersion) const;
	void EndPendingLocked(TArray<FReleasedWaiter>& OutReleased, FWaitStats& OutStats);
	void RecordReleasedLocked(TConstArrayView<FReleasedWaiter> Released);
	void ReleaseWaiters(TArray<FReleasedWaiter>&& Released);
	void LogWaitStats(const FWaitStats& Stats) const;
	void LogMismatch(const FBuildAction& Action) const;

	FUtf8SharedString ExecutorName;

	/** Guards FunctionWorkers, Waiters, the pending state, and WaitStats. */
	mutable FSharedMutex FunctionWorkersMutex;
	TMultiMap<FFunctionKey, const FBuildWorker*> FunctionWorkers;
	TMultiMap<FFunctionKey, TRefCountPtr<FWaitRequest>> Waiters;
	FWaitStats WaitStats;
	bool bWorkersPending = false;
	bool bShutDown = false;

	TArray<Tasks::FTask> ReleaseTasks;
	FMutex ReleaseTasksMutex;

	mutable TSet<FFunctionKey> LoggedMismatches;
	mutable FMutex LoggedMismatchesMutex;
};

} // UE::DerivedData
