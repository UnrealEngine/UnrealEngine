// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StreamableAsyncLoader.h"
#include "Logging/LogMacros.h"
#include "Async/UniqueLock.h"
#include "Engine/StreamableManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "ProfilingDebugging/StreamableManagerProfiling.h"
#include "Tasks/Pipe.h"

DEFINE_LOG_CATEGORY_STATIC(LogStreamableAsyncLoading, Log, All);

static float GStreamableJITAsyncLoadingInitialBatchingFactor = 0.25f;
static FAutoConsoleVariableRef CVarStreamableJITAsyncLoadingInitialBatchingFactor(
	TEXT("s.StreamableJITAsyncLoadingInitialBatchingFactor"),
	GStreamableJITAsyncLoadingInitialBatchingFactor,
	TEXT("Number of requests pushed initially to the async load queue (= Factor * NumTotalQueued)"),
	ECVF_Default
);

// Progress callbacks can fire on any thread depending on the loading state of a package (e.g. EAsyncLoadingProgress::Failed
// can be dispatched from the game thread). All just in time loaders chain subsequent requests through this pipe so that
// their request queues are consumed by a single task at a time, regardless of the thread the callback fired on.
// Static so it outlives the tasks that may release the last reference to a loader.
static UE::Tasks::FPipe GStreamableJITAsyncLoaderPipe(TEXT("StreamableJITAsyncLoaderPipe"));

static UE::Tasks::FTaskPriorityCVar GStreamableJITAsyncLoaderPipePriority(
	TEXT("s.StreamableJITAsyncLoadingPipePriority"),
	TEXT("Task priority used to chain subsequent async load requests through the just in time async loader pipe"),
	UE::Tasks::ETaskPriority::High,
	UE::Tasks::EExtendedTaskPriority::None
);

// Set once the engine starts shutting down. Pipe tasks stop kicking requests after this point
// since async loading is disallowed shortly after (see SetAsyncLoadingAllowed).
static std::atomic<bool> GStreamableJITAsyncLoaderPipeShuttingDown = false;

// Drain the pipe on engine exit. Registered once at the end of engine init, independent of any streamable manager.
static FDelayedAutoRegisterHelper GStreamableJITAsyncLoaderPipeShutdownRegistration(EDelayedRegisterRunPhase::TaskGraphSystemReady, []()
{
	// Called before the final async loading flush and before async loading is disallowed.
	// Stop kicking requests so tasks launched by the final flush do not kick a request once async loading is no longer allowed.
	FCoreDelegates::OnEnginePreExit.AddLambda([]()
	{
		GStreamableJITAsyncLoaderPipeShuttingDown.store(true);
	});

	// Called after async loading is disallowed and before OnExit, so before UObjects (and the streamable managers they own) are purged.
	// Progress callbacks from the final async loading flush may have launched tasks (only cleaning up at this point),
	// drain them so the pipe is empty before it is destroyed.
	FCoreDelegates::OnPreExit.AddLambda([]()
	{
		GStreamableJITAsyncLoaderPipe.WaitUntilEmpty();
	});
});

int32 FStreamableAsyncLoader::AddAsyncLoadRequest(const FPackagePath& InPackagePath, FLoadPackageAsyncDelegate&& InCompletionDelegate, TAsyncLoadPriority InPriority)
{
#if UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	// Count the request before issuing it so the completion callback can never decrement the in flight counter first.
	FStreamableManagerProfiling::OnStreamableQueueingForAsyncLoad();
#endif // UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	int32 RequestID = LoadPackageAsync(InPackagePath,
		NAME_None /* PackageNameToCreate */,
		MoveTemp(InCompletionDelegate) /* InCompletionDelegate */,
		PKG_None /* InPackageFlags */,
		INDEX_NONE /* InPIEInstanceID */,
		InPriority /* InPackagePriority */);
	UE_LOGF(LogStreamableAsyncLoading, Verbose, "FStreamableAsyncLoader queued async load request [Package:%ls] [Priority: %d] [RequestID]:%d", *InPackagePath.GetDebugName(), InPriority, RequestID);
	return RequestID;
}

void FStreamableAsyncLoader::StartAsyncLoadRequests()
{
	// Do nothing. Requests were already queued above.
}

FStreamableJustInTimeAsyncLoader::FStreamableJustInTimeAsyncLoader(TWeakPtr<FStreamableHandle> InHandle)
	: OwningHandle(InHandle)
{
	// The async loader is created on the game thread when the request is queued.
	check(IsInGameThread());

#if UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	FStreamableManagerProfiling::OnJITLoaderCreated();	
#endif // UE_STREAMABLE_MANAGER_PROFILING_ENABLED
}

FStreamableJustInTimeAsyncLoader::~FStreamableJustInTimeAsyncLoader()
{
	// The async loader can be destroyed on the game thread, the async loading thread or the pipe depending on ownership.
	// Ownership is transferred from the game thread to the async loader (and the pipe) once requests are queued.
	check(IsInGameThread() || IsInAsyncLoadingThread() || GStreamableJITAsyncLoaderPipe.IsInContext());
	
#if UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	FStreamableManagerProfiling::OnJITLoaderDestroyed();
#endif // UE_STREAMABLE_MANAGER_PROFILING_ENABLED
}

int32 FStreamableJustInTimeAsyncLoader::AddAsyncLoadRequest(const FPackagePath& InPackagePath, FLoadPackageAsyncDelegate&& InCompletionDelegate, TAsyncLoadPriority InPriority)
{
	// This is expected to be called on the game thread when setting up the async loader with requests.
	check(IsInGameThread());
	
	// InPriority is ignored here and queried from the handle when queueing requests.
	AsyncLoadRequests.Enqueue(InPackagePath, MoveTemp(InCompletionDelegate));
	TotalRemainingRequests.fetch_add(1, std::memory_order_relaxed);
	return INDEX_NONE;
}

void FStreamableJustInTimeAsyncLoader::StartAsyncLoadRequests()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStreamableJustInTimeAsyncLoader::StartAsyncLoadRequests);

	// This is expected to be called on the game thread when starting to queue the initial batch of requests to the async load queue.
	check(IsInGameThread());

	if(AsyncLoadRequests.IsEmpty())
	{
		return;
	}

	UE_CLOGF(OwningHandle.IsValid(), LogStreamableAsyncLoading, Verbose, "FStreamableJustInTimeAsyncLoader [%ls] started processing async load requests", *OwningHandle.Pin()->GetDebugName());

	check(!ProgressDelegate.IsValid());
	if (!ProgressDelegate.IsValid())
	{
		// Keep the loader instance alive by passing the progress delegate to the async loader until eventually cleaned up (see FStreamableJustInTimeAsyncLoader::Cleanup).
		TSharedRef<IStreamableAsyncLoader> SharedThisRef = AsShared();
		ProgressDelegate = MakeShared<FLoadPackageAsyncProgressDelegate>(FLoadPackageAsyncProgressDelegate::DelegateType::CreateLambda([SharedThisRef](FLoadPackageAsyncProgressParams& InParams)
		{
			// Can be called on any thread (see FStreamableJustInTimeAsyncLoader::MakeProgress).
			static_cast<FStreamableJustInTimeAsyncLoader&>(SharedThisRef.Get()).MakeProgress(InParams);
		}),
		// Only listen to Serialized, Fully Loaded, or Failed progress to chain requests.
		FLoadPackageAsyncProgressDelegate::BuildMask(EAsyncLoadingProgress::Serialized, EAsyncLoadingProgress::FullyLoaded, EAsyncLoadingProgress::Failed));
	}

	UpdateHandleState();

	const float ToBatch = GStreamableJITAsyncLoadingInitialBatchingFactor * AsyncLoadRequests.Num();
	int32 InitialBatchSize = FMath::Max(FMath::CeilToInt(ToBatch), 1);

	// Dequeue requests from queue before kicking off async loading so as to prevent any contention with the ALT.
	TArray<FStreamableJITAsyncLoadRequest> InitialBatchRequests;
	InitialBatchRequests.Reserve(InitialBatchSize);
	while(InitialBatchSize > 0)
	{
		FStreamableJITAsyncLoadRequest AsyncLoadRequest;
		if (!AsyncLoadRequests.Dequeue(AsyncLoadRequest))
		{
			break;
		}
		InitialBatchRequests.Emplace(MoveTemp(AsyncLoadRequest));
		--InitialBatchSize;
	}

	// The pipe can reset ProgressDelegate as soon as the first request below is kicked (see Cleanup),
	// so kick the initial batch with a game thread copy.
	const TSharedPtr<FLoadPackageAsyncProgressDelegate> GameThreadProgressDelegate = ProgressDelegate;
	for (const FStreamableJITAsyncLoadRequest& Request : InitialBatchRequests)
	{
		KickLoadingRequest(Request, GameThreadProgressDelegate);
	}
}

void FStreamableJustInTimeAsyncLoader::MakeProgress(const FLoadPackageAsyncProgressParams& InParams)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStreamableJustInTimeAsyncLoader::MakeProgress);

	switch (InParams.ProgressType)
	{
	case EAsyncLoadingProgress::Serialized:
	case EAsyncLoadingProgress::Failed:
	{
		UE_CLOGF(InParams.ProgressType == EAsyncLoadingProgress::Failed, LogStreamableAsyncLoading, Verbose, "FStreamableJustInTimeAsyncLoader received failure [Package:%ls] [GameThread:%ls] [LoadingThread:%ls]",
			*InParams.PackageName.ToString(), IsInGameThread() ? TEXT("true") : TEXT("false"), IsInActualLoadingThread() ? TEXT("true") : TEXT("false"));

		// This case can be called on the game thread, the async loading thread or other loading threads.
		// Chain subsequent requests through the pipe so that only one task consumes the request queue at a time.
		GStreamableJITAsyncLoaderPipe.Launch(TEXT("FStreamableJustInTimeAsyncLoader::ChainNextLoadingRequest"), [SharedThisRef = AsShared()]()
		{
			static_cast<FStreamableJustInTimeAsyncLoader&>(SharedThisRef.Get()).ChainNextLoadingRequest();
		}, GStreamableJITAsyncLoaderPipePriority.GetTaskPriority(), GStreamableJITAsyncLoaderPipePriority.GetExtendedTaskPriority());
		break;
	}
	case EAsyncLoadingProgress::FullyLoaded:
	{
		// This case is called when completing async load requests on the game thread.
		check(IsInGameThread());

		// Update priority and check for cancellation (safe to do so only on the game thread).
		UpdateHandleState();
		break;
	}
	default:
	{
		checkf(0, TEXT("Unexpected async loading progress type '%d'"), EnumToUnderlyingType(InParams.ProgressType));
		break;
	}		
	}
}

void FStreamableJustInTimeAsyncLoader::ChainNextLoadingRequest()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStreamableJustInTimeAsyncLoader::ChainNextLoadingRequest);

	// Expected to be called on the pipe (see case EAsyncLoadingProgress::Serialized or EAsyncLoadingProgress::Failed).
	check(GStreamableJITAsyncLoaderPipe.IsInContext());

	if (!bIsCancelled.load(std::memory_order_relaxed) && !GStreamableJITAsyncLoaderPipeShuttingDown.load())
	{
		// Queue subsequent requests as needed.
		if (!KickNextLoadingRequest())
		{
			Cleanup();
		}
	}
	else
	{
		Cleanup();
	}
}

bool FStreamableJustInTimeAsyncLoader::KickNextLoadingRequest()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FStreamableJustInTimeAsyncLoader::KickNextLoadingRequest);

	// The pipe is the only consumer of the request queue once the initial batch is kicked.
	check(GStreamableJITAsyncLoaderPipe.IsInContext());

	FStreamableJITAsyncLoadRequest AsyncLoadRequest;
	if(AsyncLoadRequests.Dequeue(AsyncLoadRequest))
	{
		KickLoadingRequest(AsyncLoadRequest, ProgressDelegate);
		return true;
	}

	return false;
}

void FStreamableJustInTimeAsyncLoader::KickLoadingRequest(const FStreamableJITAsyncLoadRequest& AsyncLoadRequest, const TSharedPtr<FLoadPackageAsyncProgressDelegate>& InProgressDelegate)
{
	const int32 LoadPriority = Priority.load(std::memory_order_relaxed);
	FLoadPackageAsyncOptionalParams LoadPackageAsyncOptionalParams =
	{
		.CompletionDelegate = MakeUnique<FLoadPackageAsyncDelegate>(AsyncLoadRequest.CompletionDelegate),
		.ProgressDelegate = InProgressDelegate,
		.PackagePriority = LoadPriority // Queue using updated priorities.
	};

#if UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	// Count the request before issuing it. This can run on the pipe while the game thread is flushing async loading,
	// so the request can complete (and decrement the in flight counter) before LoadPackageAsync returns here.
	FStreamableManagerProfiling::OnStreamableQueueingForAsyncLoad();
#endif // UE_STREAMABLE_MANAGER_PROFILING_ENABLED

	int32 RequestID = LoadPackageAsync(AsyncLoadRequest.PackagePath, MoveTemp(LoadPackageAsyncOptionalParams));
	UE_LOGF(LogStreamableAsyncLoading, Verbose, "FStreamableJustInTimeAsyncLoader queued async load request [Package:%ls] [Priority: %d] [RequestID]:%d", *AsyncLoadRequest.PackagePath.GetDebugName(), LoadPriority, RequestID);
	TotalRemainingRequests.fetch_sub(1, std::memory_order_relaxed);
}

void FStreamableJustInTimeAsyncLoader::UpdateHandleState()
{
	// Expected to be called on the game thread (see case EAsyncLoadingProgress::FullyLoaded).
	check(IsInGameThread());

	if (TSharedPtr<FStreamableHandle> Handle = OwningHandle.Pin())
	{
		if (Handle->IsUsingJustInTimeAsyncLoader())
		{
			// If still using this loader, update priorities of subsequent requests.
			Priority = Handle->GetPriority();
		}
		else
		{
			Cancel();
		}
	}
	else
	{
		Cancel();
	}
}

void FStreamableJustInTimeAsyncLoader::Cancel()
{
	// Expected to be called on the game thread (see case EAsyncLoadingProgress::FullyLoaded and UpdateHandleState).
	check(IsInGameThread());

	UE_CLOGF(OwningHandle.IsValid(), LogStreamableAsyncLoading, Verbose, 
		"FStreamableJustInTimeAsyncLoader [%ls] flagging for cancel [Remaining:%d]", 
		*OwningHandle.Pin()->GetDebugName(), TotalRemainingRequests.load(std::memory_order_relaxed));

#if UE_STREAMABLE_MANAGER_PROFILING_ENABLED
	FStreamableManagerProfiling::OnStreamablesCancelled(TotalRemainingRequests.load(std::memory_order_relaxed));
#endif

	bIsCancelled.store(true, std::memory_order_relaxed);
}

void FStreamableJustInTimeAsyncLoader::Cleanup()
{
	// Expected to be called on the pipe (see FStreamableJustInTimeAsyncLoader::ChainNextLoadingRequest).
	check(GStreamableJITAsyncLoaderPipe.IsInContext());
	
	UE_CLOGF(!AsyncLoadRequests.IsEmpty(), LogStreamableAsyncLoading, Verbose, "FStreamableJustInTimeAsyncLoader cancelled %d requests", TotalRemainingRequests.load(std::memory_order_relaxed));
	
	ProgressDelegate = nullptr;
}
