// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Map.h"
#include "Containers/Queue.h"
#include "Containers/Set.h"
#include "HAL/PlatformAtomics.h"
#include "HAL/Runnable.h"
#include "Memory/SharedBuffer.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UbaHost.h"
#include "DistributedBuildControllerInterface.h"

class FUbaControllerModule;
class FUbaHordeAgentManager;
struct FDistributedBuildTask;

class FUbaJobProcessor : public FRunnable, public TSharedFromThis<FUbaJobProcessor>
{
public:
	FUbaJobProcessor(FUbaControllerModule& InControllerModule);

	virtual ~FUbaJobProcessor() override;
	
	/** Main loop */
	virtual uint32 Run() override;
	
	/** Aborts the main loop as soon as possible */
	virtual void Stop() override;

	/** Indicates whether the job processor instance is using the UBA virtual file mechanism */
	bool IsUsingVirtualFiles() const;

	/** Indicates whether shader compile jobs should be packed into multi-job batches before dispatch, see r.UbaController.JobBatching */
	bool IsJobBatchingEnabled() const;

	/** Creates the threads and starts the main loop */
	void StartThread();
	void HandleUbaJobFinished(FDistributedBuildTask* CompileTask, FTaskOutputDataArray&& Outputs, uint32 ExitCode);

	/** Used to know when this thread has finished the main loop */
	bool IsWorkDone() const { return bIsWorkDone;};

	bool HasJobsInFlight() const;

	bool PollStats(FDistributedBuildStats& OutStats);

	/**
	 * Creates the handle tying a shared input virtual file's registration lifetime to the object owning its
	 * contents; destroying the handle (any thread) enqueues the path for deletion on the job processor thread.
	 * See IDistributedBuildController::CreateSharedInputReleaseHandle.
	 */
	TSharedPtr<void> CreateSharedInputReleaseHandle(const FString& VirtualPath);

private:

	void UpdateMaxLocalParallelJobs();
	void CalculateKnownInputs();
	void RunTaskWithUba(FDistributedBuildTask* Task);

	/**
	 * Registers a task's externalized shared inputs as UBA virtual files, deduplicated by path. Session-persistent
	 * inputs are registered once into the session's dir/file tables; the rest are registered until their release
	 * handle is destroyed, surfaced to each referencing process via the task's overlay files, and lazily
	 * re-registered from the task's carried bytes when the UBA session was recreated since their registration.
	 */
	void RegisterTaskSharedInputs(const TArray<FSharedInputDescriptor>& SharedInputs, FStringBuilderBase& OverlayFiles);

	/**
	 * Deletes the virtual files of shared inputs whose release handle was destroyed, meaning the object owning
	 * their contents is gone. Runs on the job processor thread; released paths are tombstoned because consumers
	 * may have cached their resolution, so they must never be registered again.
	 */
	void ProcessSharedInputReleases();

	/** Re-registers all session-persistent shared inputs with a freshly created UBA session (the registry outlives idle-timeout session restarts). */
	void RegisterPersistentSharedInputsWithSession();

	void StartUba();
	void ShutDownUba();

	void UpdateStats();

	void SaveSnapshotOfTrace();

	/** The runnable thread */
	FRunnableThread* Thread = nullptr;

	FUbaControllerModule& ControllerModule;

	int32 MaxLocalParallelJobs = 0;
	
	/** Used to abort the current processing loop */
	TAtomic<bool> bForceStop;
	
	/** Used to abort the current processing loop */
	uint32 LastTimeCheckedForTasks = 0;
	
	/** Set to true when the main loop finishes*/
	bool bIsWorkDone = false;

	FString TraceOutputFilename;

	uba::NetworkServer* UbaServer = nullptr;
	uba::StorageServer* UbaStorageServer = nullptr;
	uba::SessionServer* UbaSessionServer = nullptr;
	uba::Scheduler* UbaScheduler = nullptr;
	TUniquePtr<FUbaHordeAgentManager> HordeAgentManager;

	uint32 KnownInputsCount = 0;
	TArray<uba::tchar> KnownInputsBuffer;

	uba::CallbackLogWriter LogWriter;

	FCriticalSection StatsLock;
	FDistributedBuildStats Stats;

	struct FRegisteredSharedInput
	{
		/** Contents for re-registering with a freshly created session; only kept for session-persistent inputs (the rest arrive with every task referencing them). */
		FSharedBuffer Bytes;

		bool bSessionPersistent = false;

		/** Value of SessionGeneration when the virtual file was last registered; a stale value means the registration died with an earlier session. */
		uint32 SessionGeneration = 0;
	};

	/**
	 * Shared inputs registered as UBA virtual files, keyed by session-stable virtual path. Persistent entries (a
	 * bounded set) live for the processor's lifetime and are re-registered when the UBA session is recreated after
	 * an idle shutdown; the rest live until their release handle is destroyed and are lazily re-registered from
	 * task-carried bytes after a session restart. Only accessed on the job processor thread.
	 */
	TMap<FString, FRegisteredSharedInput> RegisteredSharedInputs;

	/** Incremented by StartUba. Virtual file registrations die with their session, so entries stamped with an older value must register again before use. */
	uint32 SessionGeneration = 0;

	using FSharedInputReleaseQueue = TQueue<FString, EQueueMode::Mpsc>;

	/**
	 * Paths whose release handle was destroyed, pending deletion on the job processor thread. Handles share
	 * ownership of the queue instead of referencing the processor, so a release arriving after shutdown just
	 * enqueues into a queue nobody drains and the entries die with the last handle.
	 */
	TSharedPtr<FSharedInputReleaseQueue> PendingSharedInputReleases;

	/** Hashes of released shared input paths. Consumers may hold cached resolutions of a released path, so registering one again is a lifetime bug (see ProcessSharedInputReleases). */
	TSet<uint64> ReleasedSharedInputHashes;
};