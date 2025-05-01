// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "Containers/Set.h"
#include "IO/IoStoreOnDemand.h"
#include "IO/PackageId.h"
#include "IO/IoStoreOnDemandInternals.h"
#include "IO/IoAllocators.h"
#include "OnDemandIoStore.h"
#include "Tasks/Pipe.h"

#include <atomic>

class FIoBuffer;

namespace UE::IoStore
{

class FOnDemandHttpThread;
class FOnDemandIoStore;

using FSharedOnDemandContainer = TSharedPtr<struct FOnDemandContainer, ESPMode::ThreadSafe>;

namespace Private
{

////////////////////////////////////////////////////////////////////////////////
struct FResolvedContainerChunks
{
	FSharedOnDemandContainer	Container;
	TArray<int32>				EntryIndices;
	uint64						TotalSize = 0;
};

////////////////////////////////////////////////////////////////////////////////
void ResolvePackageDependencies(
	const TSet<FPackageId>& PackageIds,
	bool bIncludeSoftReferences,
	TSet<FPackageId>& OutResolved,
	TSet<FPackageId>& OutMissing);

////////////////////////////////////////////////////////////////////////////////
void ResolveChunksToInstall(
	const TSet<FSharedOnDemandContainer>& Containers,
	const TSet<FPackageId>& PackageIds,
	bool bIncludeSoftReferences,
	TArray<FResolvedContainerChunks>& OutResolvedContainerChunks,
	TSet<FPackageId>& OutMissing);

} // namespace Private

////////////////////////////////////////////////////////////////////////////////
class FOnDemandContentInstaller
{
	struct FChunkHttpRequestHandle
	{
		void*	Handle = nullptr;
		int32	ContainerIndex = INDEX_NONE;
		int32	EntryIndex = INDEX_NONE;
	};

	struct FInstallRequestState
	{
		FSharedInternalInstallRequest				Request;
		TArray<Private::FResolvedContainerChunks>	ResolvedChunks;
		TArray<FChunkHttpRequestHandle>				HttpRequestHandles;
		FString										ErrorReason;
		FOnDemandInstallProgress					Progress;
		uint64										ResolvedChunkCount = 0;
		uint64										DownloadedChunkCount = 0;
		uint64										LastProgressCycles = 0;
		uint64										StartTimeCycles = FPlatformTime::Cycles64();
		int32										Priority = 0; 
		uint32										SeqNo = 0;
		std::atomic_bool							bHttpRequestsIssued{false};
	};

	static bool ByInstallPriority(const FInstallRequestState& LHS, const FInstallRequestState& RHS)
	{
		if (LHS.Priority == RHS.Priority)
		{
			return LHS.SeqNo < RHS.SeqNo;
		}

		return LHS.Priority > RHS.Priority;
	}

public:
									FOnDemandContentInstaller(FOnDemandIoStore& IoStore, FOnDemandHttpThread& HttpClient);
									~FOnDemandContentInstaller();

	FSharedInternalInstallRequest	Enqueue(
										FOnDemandInstallArgs&& Args,
										FOnDemandInstallCompleted&& OnCompleted,
										FOnDemandInstallProgressed&& OnProgress);
	void							Cancel(FSharedInternalInstallRequest InstallRequest);
	void							UpdatePriority(FSharedInternalInstallRequest InstallRequest, int32 NewPriority);

	void							EnqueuePurge(FOnDemandPurgeArgs&& Args, FOnDemandPurgeCompleted&& OnCompleted);
	void							EnqueueDefrag(FOnDemandDefragArgs&& Args, FOnDemandDefragCompleted&& OnCompleted);

private:
	void							ProcessRequest(FInstallRequestState& RequestState);
	void							TryStartDownloadChunks();
	void							StartDownloadChunks(FInstallRequestState& RequestState, bool bRemoveAlreadyCachedChunks);
	void							ProcessDownloadedChunk(
										FInstallRequestState& RequestState,
										FChunkHttpRequestHandle& HttpRequest,
										uint32 HttpStatusCode,
										FString&& ErrorReason,
										FIoBuffer&& Chunk);
	void							NotifyProgress(FInstallRequestState& RequestState);
	void							CompleteRequest(FInstallRequestState& RequestState);
	void							Shutdown();

	using FInstallRequestStateMap	= TMap<FSharedInternalInstallRequest, FInstallRequestState*>;
	using FRequestStateAllocator	= TSingleThreadedSlabAllocator<FInstallRequestState>;

	FOnDemandIoStore&				IoStore;
	FOnDemandHttpThread&			HttpClient;
	UE::Tasks::FPipe				InstallerPipe;

	FMutex							Mutex;
	FInstallRequestStateMap			RequestStateByHandle;
	FRequestStateAllocator			RequestStateAllocator;
	TArray<FInstallRequestState*>	RequestQueue;
	FInstallRequestState*			CurrentRequest = nullptr;
	uint32							NextInstallSeqNo = 0;
	std::atomic_bool				bShuttingDown{false};
};

} // namespace UE::IoStore
