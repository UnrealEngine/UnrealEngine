// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/PlatformProcess.h"
#include "SceneData.h"
#include "SceneData/SceneDataId.h"
#include "Tasks/Task.h"
#include "TestCommon/CoreUtilities.h"
#include "TestHarness.h"

namespace SceneData::Tests
{

class FTestId : public TId<FTestId>
{
public:
	using TId::TId;
};

using FTestManager = TDataManager<FTestId>;

/**
 * A synchronization and lifetime domain of its own.
 * Declare it before the managers and resources, so they are destroyed first; the destructors then check that nothing leaked: no resource id still registered, no task or event still tracked.
 */
struct FTestDomain
{
	FDependencyManager DependencyManager;
	FLifetimeDomain LifetimeDomain { DependencyManager };
};

/** BeginPreUpdate to LockAllocations: in deferred mode the frees so far are marked deleted, then the allocations are committed. */
inline void BeginUpdate(FTestManager& Manager)
{
	Manager.BeginPreUpdate();
	Manager.EndPreUpdate();
	Manager.UnlockAllocations();
	Manager.LockAllocations();
}

/** EndUpdate launches a task, which runs async under FForceParallelTasksScope and so needs a sync scope, as on the render thread. */
inline void RunUpdate(FTestManager& Manager)
{
	BeginUpdate(Manager);
	FSyncScope SyncScope(Manager.GetDependencyManager());
	Manager.EndUpdate();
}

/**
 * Launches processing tasks asynchronously although the test program has no threaded renderer.
 * Starts the task workers for that: without them a launched task runs on the launching thread before the launch returns, and no test can catch a missing wait.
 */
struct FForceParallelTasksScope
{
	FForceParallelTasksScope()
		: bPrevious(FDependencyManager::bForceParallelTasks)
		, bStartedTaskGraph(!FTaskGraphInterface::IsRunning())
	{
		if (bStartedTaskGraph)
		{
			InitTaskGraph(true);
		}
		FDependencyManager::bForceParallelTasks = true;
	}

	~FForceParallelTasksScope()
	{
		FDependencyManager::bForceParallelTasks = bPrevious;
		if (bStartedTaskGraph)
		{
			CleanupTaskGraph();
		}
	}

	UE_NONCOPYABLE(FForceParallelTasksScope);

	bool bPrevious;
	bool bStartedTaskGraph;
};

/** Whether tasks can run beside the test thread. A test of task ordering returns early when they cannot. */
inline bool CanRunTasksAsync()
{
	if (!FPlatformProcess::SupportsMultithreading())
	{
		WARN("Skipped: the ordering of asynchronous tasks needs multithreading.");
		return false;
	}
	return true;
}

/** A task that completes once Gate is triggered, to hold back the first task of an ordering test until the later ones are launched. */
inline UE::Tasks::FTask MakeGatedTask(UE::Tasks::FTaskEvent& Gate)
{
	return UE::Tasks::Launch(TEXT("SceneDataTests.Gate"), []() {}, UE::Tasks::Prerequisites(Gate));
}

/**
 * Triggers Gate from another thread after a delay, so that a call on the test thread that must wait for the gated task is already blocked when the gate opens.
 * Wait for the returned task before Gate goes out of scope.
 */
inline UE::Tasks::FTask TriggerGateLater(UE::Tasks::FTaskEvent& Gate)
{
	return UE::Tasks::Launch(TEXT("SceneDataTests.TriggerGate"), [&Gate]()
	{
		FPlatformProcess::Sleep(0.1f);
		Gate.Trigger();
	});
}

/** Counts its live instances, to observe when an array constructs and destructs elements. */
struct FLifetimeCounter
{
	FLifetimeCounter()
	{
		++NumAlive;
	}

	FLifetimeCounter(const FLifetimeCounter& Other)
		: Value(Other.Value)
	{
		++NumAlive;
	}

	FLifetimeCounter& operator=(const FLifetimeCounter& Other) = default;

	~FLifetimeCounter()
	{
		--NumAlive;
	}

	int32 Value = 0;

	inline static int32 NumAlive = 0;
};

}
