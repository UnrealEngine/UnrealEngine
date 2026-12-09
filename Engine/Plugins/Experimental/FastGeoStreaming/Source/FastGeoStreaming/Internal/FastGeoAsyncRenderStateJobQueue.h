// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Tasks/Task.h"
#include "Tasks/Pipe.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "FastGeoContainer.h"

class FSceneInterface;

struct FFastGeoAsyncRenderStateJobQueue
{
	FFastGeoAsyncRenderStateJobQueue(FSceneInterface* Scene);
	~FFastGeoAsyncRenderStateJobQueue();

	enum class EJobType
	{
		PrecachePSOs,
		CreateRenderState,
		DestroyRenderState,
#if !WITH_EDITOR && UE_WITH_PSO_PRECACHING
		DeferredCreateRenderState,
		RecreateRenderState,
#endif
	};

	struct FJob
	{
		FJob(UFastGeoContainer* InFastGeo, EJobType InType)
			: FastGeo(InFastGeo)
			, Type(InType)
		{}

		void Execute() const;
		void OnPostExecute_GameThread() const;

		inline bool operator == (const FJob& Other) const
		{
			// Compare index and serial number rather than the resolved objects: TWeakObjectPtr::operator== reports any two
			// stale pointers as equal, while GetTypeHash below keeps hashing their distinct index/serial pairs. That would
			// break the TSet invariant that equal elements hash identically. TWeakObjectPtrSetKeyFuncs pairs the same two
			// operations for the same reason.
			return FastGeo.HasSameIndexAndSerialNumber(Other.FastGeo) && (Type == Other.Type);
		}

		friend inline uint32 GetTypeHash(const FJob& InJob)
		{
			return GetTypeHash(TPair<TWeakObjectPtr<UFastGeoContainer>, EJobType>{InJob.FastGeo, InJob.Type});
		}

		// Weak rather than raw: a job can outlive the container it references, and FWeakObjectPtr
		// stores an object index and serial number instead of the object address, so resolving it
		// never reads memory that may already have been reclaimed.
		TWeakObjectPtr<UFastGeoContainer> FastGeo;
		EJobType Type;
	};

	struct FJobSet
	{
		void Add(const FJob& Job)
		{
			Jobs.Add(Job);
		}

		int32 Remove(const FJob& Job)
		{
			return Jobs.Remove(Job);
		}

		bool IsEmpty() const
		{
			return Jobs.IsEmpty();
		}

		void Execute() const;
		void OnPostExecute_GameThread() const;

	private:
		TSet<FJob> Jobs;
	};

	void Tick(bool bForceWaitCompletion);
	void AddJob(const FJob& Job);
	bool IsCompleted() const;

	/**
	 * Waits until every launched job set that is no longer gated on level streaming has finished executing on its worker.
	 * Job sets still gated have not started, so they stay gated. Jobs not launched yet stay pending, and completed jobs are not post-processed. Game thread only.
	 */
	void WaitForReleasedAsyncTasksExecution();

private:

	void Launch();
	void WaitForAsyncTasksExecution();
	bool AreAsyncTasksExecuted() const;
	void OnAsyncTasksExecuted();
	void OnUpdateLevelStreamingDone();
	void TriggerIsReadyToRunAsyncTasksEvent();

	FSceneInterface* Scene;
	FDelegateHandle OnAllLevelsChangedHandle;
	using FJobs = TUniquePtr<FJobSet>;
	FJobs PendingJobs;
	// PipedJobs and PipeTasks are parallel arrays kept aligned by index: PipeTasks[i] is the
	// pipe task that executes PipedJobs[i]. Both are appended to in Launch() and removed at
	// matching indices in Tick() and OnAsyncTasksExecuted(). All mutations must preserve the
	// alignment invariant (PipedJobs.Num() == PipeTasks.Num()).
	TArray<FJobs> PipedJobs;
	TArray<UE::Tasks::FTask> PipeTasks;
	TOptional<UE::Tasks::FTaskEvent> IsReadyToRunAsyncTasksEvent;
	// Number of tasks at the end of PipeTasks that are still gated on IsReadyToRunAsyncTasksEvent. Gated tasks always form the tail:
	// Launch appends them, Tick only removes completed tasks, and triggering the event releases all of them at once.
	int32 NumGatedPipeTasks = 0;
	UE::Tasks::FPipe Pipe{ TEXT("FastGeoAsyncJobQueue") };
};