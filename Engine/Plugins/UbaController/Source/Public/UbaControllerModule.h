// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Queue.h"
#include "DistributedBuildControllerInterface.h"
#include "HAL/CriticalSection.h"

class FUbaJobProcessor;
struct FTaskCommandData;

DECLARE_LOG_CATEGORY_EXTERN(LogUbaController, Log, All);

class FUbaControllerModule : public IDistributedBuildController , public TSharedFromThis<FUbaControllerModule>
{
public:
	
	FUbaControllerModule();
	virtual ~FUbaControllerModule() override;
	
	UBACONTROLLER_API static FUbaControllerModule& Get();
	UBACONTROLLER_API virtual bool IsSupported() override final;

	virtual const FString GetName() override final { return FString("UBA Controller"); };
	
	virtual void StartupModule() override final;
	virtual void ShutdownModule() override final;
	virtual void InitializeController() override final;
	virtual bool SupportsLocalWorkers() override final;
	virtual FString CreateUniqueFilePath() override final;
	virtual bool SupportsVirtualFiles() const override final;
	virtual FString GetSharedInputVirtualFileRoot() const override final;
	virtual void SaveDiagnosticSnapshot() override final;
	virtual const FLogCategoryBase* GetLogCategory() const override final;
	virtual bool IsJobBatchingEnabled() const override final;
	virtual TSharedPtr<void> CreateSharedInputReleaseHandle(const FString& VirtualPath) override final;
	virtual TFuture<FDistributedBuildTaskResult> EnqueueTask(const FTaskCommandData& CommandData) override final;
	virtual bool PollStats(FDistributedBuildStats& OutStats) override final;

	void CleanWorkingDirectory() const;

	const FString& GetRootWorkingDirectory() const { return RootWorkingDirectory; }
	const FString& GetWorkingDirectory() const { return WorkingDirectory; }
	const FString& GetDebugInfoPath() const { return DebugInfoPath; }

	// Queue of tasks submitted by the engine, but not yet dispatched to the controller.
	// Mpsc to allow feeding tasks from multiple unrelated sources.
	TQueue<FDistributedBuildTask*, EQueueMode::Mpsc> PendingRequestedCompilationTasks;
	std::atomic<uint32> PendingRequestedCompilationCount;

	// Consumer-facing trace snapshot request, serviced by the job processor on its own thread.
	std::atomic<bool> bTraceSnapshotRequested = false;

	// Event used to wake the FUbaJobProcessor instance when new tasks are available or a shutdown is requested (the instance will block on this event when out of work)
	FEventRef ProcessorWakeEvent;

	virtual void SetMaxLocalWorkers(int32 InMaxNumLocalWorkers) override final
	{
		MaxNumLocalWorkers = InMaxNumLocalWorkers;
	}

	virtual void AddTransientOutputFolder(const FString& InFolder) override final
	{
		TransientOutputFolders.AddUnique(InFolder);
	}

	virtual void SetTaskMessageHandler(FTaskMessageHandler Handler) override final;

	/**
	 * Runs the registered handler for a message sent by a running task. Returns the number of bytes written into
	 * Response, or 0 when no handler is registered or it could not handle the message.
	 */
	int32 HandleTaskMessage(TConstArrayView<uint8> Request, TArrayView<uint8> Response) const;

	const TArray<FString>& GetTransientOutputFolders() const { return TransientOutputFolders; }

	inline int32 GetMaxNumLocalWorkers() const
	{
		return MaxNumLocalWorkers;
	}

	static FString GetTempDir();

private:
	void LoadDependencies();

	/** Creates WorkingDirectory with required structure for use and cleanup. */
	void CreateWorkingDirectory() const;

	void StartDispatcherThread();
	void StopAndWaitForDispatcherThread();

	bool bSupported;
	bool bModuleInitialized;
	bool bControllerInitialized;
	
	FString RootWorkingDirectory;
	FString WorkingDirectory;
	FString DebugInfoPath;
	TArray<FString> TransientOutputFolders;

	/**
	 * Handler for messages from running tasks, and the lock ordering its teardown: unregistering takes the lock
	 * exclusively, so it cannot return while a call is still running and a handler is free to capture state that
	 * dies with the registrant.
	 */
	mutable FRWLock TaskMessageHandlerLock;
	FTaskMessageHandler TaskMessageHandler;

	TAtomic<int32> NextFileID;
	TAtomic<int32> NextTaskID;
	TAtomic<int32> MaxNumLocalWorkers = -1;

	TUniquePtr<FUbaJobProcessor> JobDispatcherThread;
};
