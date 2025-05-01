// Copyright Epic Games, Inc. All Rights Reserved.

#include "OnDemandContentInstaller.h"

#include "Algo/RemoveIf.h"
#include "Async/UniqueLock.h"
#include "Containers/RingBuffer.h"
#include "HAL/Platform.h"
#include "IO/IoBuffer.h"
#include "IO/IoChunkId.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStoreOnDemand.h"
#include "Serialization/PackageStore.h"
#include "IO/IoStatus.h"
#include "Misc/Timespan.h"
#include "Misc/PackageName.h"
#include "OnDemandHttpThread.h"
#include "OnDemandInstallCache.h"
#include "OnDemandIoStore.h"
#include "OnDemandPackageStoreBackend.h"
#include "Statistics.h"

namespace UE::IoStore
{
	namespace CVars
	{
#if !UE_BUILD_SHIPPING
		FString IoStoreErrorOnRequest = "";
		static FAutoConsoleVariableRef CVar_IoStoreErrorOnRequest(
			TEXT("iostore.ErrorOnRequest"),
			IoStoreErrorOnRequest,
			TEXT("When the request with a debug name partially matching this cvar is found iostore will error with a random error.")
			);
#endif
	}
namespace Private
{

////////////////////////////////////////////////////////////////////////////////
void ResolvePackageDependencies(
	const TSet<FPackageId>& PackageIds,
	bool bIncludeSoftReferences,
	TSet<FPackageId>& OutResolved,
	TSet<FPackageId>& OutMissing)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::ResolvePackageDependencies);

	TRingBuffer<FPackageId> Queue;
	TSet<FPackageId>		Visitied;

	Visitied.Reserve(PackageIds.Num());
	Queue.Reserve(PackageIds.Num());
	for (const FPackageId& PackageId : PackageIds)
	{
		Queue.Add(PackageId);
	}

	FPackageStore& PackageStore = FPackageStore::Get();
	FPackageStoreReadScope _(PackageStore);

	while (!Queue.IsEmpty())
	{
		FPackageId PackageId = Queue.PopFrontValue();
		{
			FName		SourcePackageName;
			FPackageId	RedirectedToPackageId;
			if (PackageStore.GetPackageRedirectInfo(PackageId, SourcePackageName, RedirectedToPackageId))
			{
				PackageId = RedirectedToPackageId;
			}
		}

		bool bIsAlreadyInSet = false;
		Visitied.Add(PackageId, &bIsAlreadyInSet);
		if (bIsAlreadyInSet)
		{
			continue;
		}

		FPackageStoreEntry PackageStoreEntry;
		const EPackageStoreEntryStatus EntryStatus = PackageStore.GetPackageStoreEntry(PackageId, NAME_None, PackageStoreEntry);
		if (EntryStatus != EPackageStoreEntryStatus::Missing)
		{
			OutResolved.Add(PackageId);
			for (const FPackageId& ImportedPackageId : PackageStoreEntry.ImportedPackageIds)
			{
				if (!Visitied.Contains(ImportedPackageId))
				{
					Queue.Add(ImportedPackageId);
				}
			}

			if (bIncludeSoftReferences)
			{
				TConstArrayView<FPackageId> SoftReferences;
				TConstArrayView<uint32> Indices = PackageStore.GetSoftReferences(PackageId, SoftReferences);
				for (uint32 Idx : Indices)
				{
					const FPackageId& SoftRef = SoftReferences[Idx];
					if (!Visitied.Contains(SoftRef))
					{
						Queue.Add(SoftRef);
					}
				}
			}
		}
		else
		{
			OutMissing.Add(PackageId);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////
void ResolveChunksToInstall(
	const TSet<FSharedOnDemandContainer>& Containers,
	const TSet<FPackageId>& PackageIds,
	bool bIncludeSoftReferences,
	TArray<FResolvedContainerChunks>& OutResolvedContainerChunks,
	TSet<FPackageId>& OutMissing)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::ResolveChunksToInstall);

	// For now we always download these required chunks
	for (const FSharedOnDemandContainer& Container : Containers)
	{
		FResolvedContainerChunks& ResolvedChunks = OutResolvedContainerChunks.AddDefaulted_GetRef();
		ResolvedChunks.Container = Container;

		for (int32 EntryIndex = 0; const FIoChunkId& ChunkId : Container->ChunkIds)
		{
			switch(ChunkId.GetChunkType())
			{
				case EIoChunkType::ExternalFile:
				case EIoChunkType::ShaderCodeLibrary:
				case EIoChunkType::ShaderCode:
				{
					ResolvedChunks.EntryIndices.Emplace(EntryIndex); 
					ResolvedChunks.TotalSize += Container->ChunkEntries[EntryIndex].EncodedSize;
				}
				default:
					break;
			}
			++EntryIndex;
		}
	}

	auto FindChunkEntry = [&OutResolvedContainerChunks](const FIoChunkId& ChunkId, int32& OutIndex) -> FResolvedContainerChunks*
	{
		for (FResolvedContainerChunks& ContainerChunks : OutResolvedContainerChunks)
		{
			if (OutIndex = ContainerChunks.Container->FindChunkEntryIndex(ChunkId); OutIndex != INDEX_NONE)
			{
				return &ContainerChunks; 
			}
		}
		return nullptr; 
	};

	TSet<FPackageId> ResolvedPackageIds;
	ResolvePackageDependencies(
		PackageIds,
		bIncludeSoftReferences,
		ResolvedPackageIds,
		OutMissing);

	// Resolve all chunk entries from the resolved package ID's
	for (const FPackageId& PackageId : ResolvedPackageIds)
	{
		const FIoChunkId PackageChunkId				= CreatePackageDataChunkId(PackageId);
		int32 EntryIndex							= INDEX_NONE; 
		FResolvedContainerChunks* ResolvedChunks	= FindChunkEntry(PackageChunkId, EntryIndex);

		if (ResolvedChunks == nullptr) 
		{
			// The chunk resides in a base game container
			continue;
		}

		check(EntryIndex != INDEX_NONE);
		FOnDemandContainer& Container	= *ResolvedChunks->Container; 

		ResolvedChunks->EntryIndices.Emplace(EntryIndex); 
		ResolvedChunks->TotalSize += Container.ChunkEntries[EntryIndex].EncodedSize;

		// TODO: Installing optional bulkdata should probably be an install argument
		const EIoChunkType AdditionalPackageChunkTypes[] =
		{
			EIoChunkType::BulkData,
			EIoChunkType::OptionalBulkData,
			EIoChunkType::MemoryMappedBulkData 
		};

		for (EIoChunkType ChunkType : AdditionalPackageChunkTypes)
		{
			// TODO: For Mutable we need to traverse all possible bulk data chunk indices?
			const FIoChunkId ChunkId = CreateBulkDataIoChunkId(PackageId.Value(), 0, 0, ChunkType);
			if (ResolvedChunks = FindChunkEntry(ChunkId, EntryIndex); ResolvedChunks != nullptr)
			{
				check(EntryIndex != INDEX_NONE);
				FOnDemandContainer& OtherContainer = *ResolvedChunks->Container;
				ResolvedChunks->EntryIndices.Emplace(EntryIndex);
				ResolvedChunks->TotalSize += OtherContainer.ChunkEntries[EntryIndex].EncodedSize;
			}
		}
	}
}

} // namespace Private

////////////////////////////////////////////////////////////////////////////////
FOnDemandContentInstaller::FOnDemandContentInstaller(FOnDemandIoStore& InIoStore, FOnDemandHttpThread& InHttpClient)
	: IoStore(InIoStore)
	, HttpClient(InHttpClient)
	, InstallerPipe(TEXT("IoStoreOnDemandInstallerPipe"))
{
}

FOnDemandContentInstaller::~FOnDemandContentInstaller()
{
	Shutdown();
}

FSharedInternalInstallRequest FOnDemandContentInstaller::Enqueue(
	FOnDemandInstallArgs&& Args,
	FOnDemandInstallCompleted&& OnCompleted,
	FOnDemandInstallProgressed&& OnProgress)
{
	FSharedInternalInstallRequest InstallRequest = MakeShared<FOnDemandInternalInstallRequest, ESPMode::ThreadSafe>(
		MoveTemp(Args),
		MoveTemp(OnCompleted),
		MoveTemp(OnProgress));
	
	FInstallRequestState* RequestState = nullptr;
	{
		UE::TUniqueLock Lock(Mutex);
		RequestState			= RequestStateAllocator.Construct();
		RequestState->SeqNo		= NextInstallSeqNo++;
		RequestState->Request	= InstallRequest;

		RequestStateByHandle.Add(InstallRequest, RequestState);
	}

	FOnDemandContentInstallerStats::OnRequestEnqueued();

	InstallerPipe.Launch(
		TEXT("ProcessIoStoreOnDemandInstallRequest"),
		[this, RequestState] { ProcessRequest(*RequestState); },
		UE::Tasks::ETaskPriority::BackgroundLow);

	return InstallRequest;
}

void FOnDemandContentInstaller::Cancel(FSharedInternalInstallRequest InstallRequest)
{
	InstallerPipe.Launch(
		TEXT("CancelIoStoreOnDemandInstallRequest"),
		[this, InstallRequest]
		{
			EIoErrorCode Expected = EIoErrorCode::Unknown;
			if (InstallRequest->ErrorCode.compare_exchange_strong(Expected, EIoErrorCode::Cancelled) == false)
			{
				return;
			}

			UE_LOG(LogIoStoreOnDemand, Log, TEXT("Cancelling install request, ContentHandle=(%s)"),
				*LexToString(InstallRequest->Args.ContentHandle));

			FInstallRequestState* ToComplete = nullptr;
			{
				UE::TUniqueLock Lock(Mutex);
				if (FInstallRequestState* RequestState = RequestStateByHandle.FindRef(InstallRequest))
				{
					if (RequestQueue.Remove(RequestState) > 0)
					{
						ToComplete = RequestState;
						RequestQueue.Heapify(ByInstallPriority);
					}
				}
			}

			if (ToComplete != nullptr)
			{
				CompleteRequest(*ToComplete);
			}
		});
}

void FOnDemandContentInstaller::UpdatePriority(FSharedInternalInstallRequest InstallRequest, int32 NewPriority)
{
	InstallerPipe.Launch(
		TEXT("UpdateIoStoreOnDemandInstallRequestPriority"),
		[this, InstallRequest, NewPriority]
		{
			UE::TUniqueLock Lock(Mutex);
			if (FInstallRequestState* RequestState = RequestStateByHandle.FindRef(InstallRequest))
			{
				UE_LOG(LogIoStoreOnDemand, Log, TEXT("Updating install request priority, ContentHandle=(%s), CurrentPriority=%d, NewPriority=%d"),
					*LexToString(InstallRequest->Args.ContentHandle), RequestState->Priority, NewPriority);

				RequestState->Priority = NewPriority;

				if (RequestState->bHttpRequestsIssued.load(std::memory_order_relaxed))
				{
					for (FChunkHttpRequestHandle& PendingHttpRequest : RequestState->HttpRequestHandles)
					{
						if (PendingHttpRequest.Handle != nullptr)
						{
							HttpClient.ReprioritizeRequest(PendingHttpRequest.Handle, RequestState->Priority);
						}
					}
				}
				else
				{
					RequestQueue.Heapify(ByInstallPriority);
				}
			}
		});
}

void FOnDemandContentInstaller::EnqueuePurge(FOnDemandPurgeArgs&& Args, FOnDemandPurgeCompleted&& OnCompleted)
{
	InstallerPipe.Launch(
		TEXT("ProcessIoStoreOnDemandPurgeRequest"),
		[this, Args = MoveTemp(Args), OnCompleted = MoveTemp(OnCompleted), StartTimeCycles = FPlatformTime::Cycles64()]() mutable
		{
			const bool bDefrag = EnumHasAnyFlags(Args.Options, EOnDemandPurgeOptions::Defrag);
			const uint64* BytesToPurge = Args.BytesToPurge.GetPtrOrNull();

			FOnDemandPurgeResult Result;
			Result.Status = IoStore.InstallCache->PurgeAllUnreferenced(bDefrag, BytesToPurge);

			const uint64 DurationCycles = FPlatformTime::Cycles64() - StartTimeCycles;
			Result.DurationInSeconds = FPlatformTime::ToSeconds64(DurationCycles);

			if (OnCompleted)
			{
				if (EnumHasAnyFlags(Args.Options, EOnDemandPurgeOptions::CallbackOnGameThread))
				{
					ExecuteOnGameThread(
						UE_SOURCE_LOCATION,
						[OnCompleted = MoveTemp(OnCompleted), Result = MoveTemp(Result)]() mutable
						{
							OnCompleted(MoveTemp(Result));
						});
				}
				else
				{
					OnCompleted(MoveTemp(Result));
				}
			}
		},
		UE::Tasks::ETaskPriority::BackgroundLow
	);
}

void FOnDemandContentInstaller::EnqueueDefrag(FOnDemandDefragArgs&& Args, FOnDemandDefragCompleted&& OnCompleted)
{
	InstallerPipe.Launch(
		TEXT("ProcessIoStoreOnDemandDefragRequest"),
		[this, Args = MoveTemp(Args), OnCompleted = MoveTemp(OnCompleted), StartTimeCycles = FPlatformTime::Cycles64()]() mutable
		{
			const uint64* BytesToFree = Args.BytesToFree.GetPtrOrNull();

			FOnDemandDefragResult Result;
			Result.Status = IoStore.InstallCache->DefragAll(BytesToFree);

			const uint64 DurationCycles = FPlatformTime::Cycles64() - StartTimeCycles;
			Result.DurationInSeconds = FPlatformTime::ToSeconds64(DurationCycles);

			if (OnCompleted)
			{
				if (EnumHasAnyFlags(Args.Options, EOnDemandDefragOptions::CallbackOnGameThread))
				{
					ExecuteOnGameThread(
						UE_SOURCE_LOCATION,
						[OnCompleted = MoveTemp(OnCompleted), Result = MoveTemp(Result)]() mutable
						{
							OnCompleted(MoveTemp(Result));
						});
				}
				else
				{
					OnCompleted(MoveTemp(Result));
				}
			}
		},
		UE::Tasks::ETaskPriority::BackgroundLow
	);
}

void FOnDemandContentInstaller::ProcessRequest(FInstallRequestState& RequestState)
{
	using namespace UE::IoStore::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::ProcessRequest);

	FOnDemandInternalInstallRequest& Request = *RequestState.Request;

	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Processing install request, ContentHandle=(%s)"),
		*LexToString(Request.Args.ContentHandle));

	if (Request.Args.ContentHandle.IsValid() == false)
	{
		Request.ErrorCode			= EIoErrorCode::InvalidParameter;
		RequestState.ErrorReason	= TEXT("Invalid content handle");

		return CompleteRequest(RequestState);
	}

	const TSharedPtr<FOnDemandInternalContentHandle>& ContentHandle = Request.Args.ContentHandle.Handle;
	if (ContentHandle->IoStore.IsValid() == false)
	{
		// First time this content handle is used
		ContentHandle->IoStore = IoStore.AsWeak();
	}

	TSet<FSharedOnDemandContainer> ContainersForInstallation;
	TSet<FPackageId> PackageIdsToInstall;
	if (FIoStatus Status = IoStore.GetContainersAndPackagesForInstall(
		Request.Args.MountId,
		Request.Args.TagSets,
		Request.Args.PackageIds,
		ContainersForInstallation,
		PackageIdsToInstall); !Status.IsOk())
	{
		Request.ErrorCode			= Status.GetErrorCode();
		RequestState.ErrorReason	= Status.ToString(); 

		return CompleteRequest(RequestState);
	}


#if !UE_BUILD_SHIPPING
	if (!UE::IoStore::CVars::IoStoreErrorOnRequest.IsEmpty())
	{
		if (FCString::Strstr(*ContentHandle->DebugName, *UE::IoStore::CVars::IoStoreErrorOnRequest) != nullptr || 
			FCString::Strstr(*Request.Args.DebugName, *UE::IoStore::CVars::IoStoreErrorOnRequest) != nullptr)
		{
			Request.ErrorCode = (EIoErrorCode)((FMath::Rand() / (RAND_MAX / ((int)EIoErrorCode::Last-1))) + 1);
			RequestState.ErrorReason = FString::Printf(TEXT("Debug error requested on debug name %s"), *UE::IoStore::CVars::IoStoreErrorOnRequest);
			return CompleteRequest(RequestState);
		}
	}
#endif


	if (Request.ErrorCode.load(std::memory_order_relaxed) == EIoErrorCode::Cancelled)
	{
		return CompleteRequest(RequestState);
	}

	TSet<FPackageId> Missing;
	const bool bIncludeSoftReferences = EnumHasAnyFlags(Request.Args.Options, EOnDemandInstallOptions::InstallSoftReferences);
	Private::ResolveChunksToInstall(
		ContainersForInstallation,
		PackageIdsToInstall,
		bIncludeSoftReferences,
		RequestState.ResolvedChunks,
		Missing);

	// Check the other I/O backends for missing package chunks
	if (Missing.IsEmpty() == false)
	{
		FIoDispatcher& IoDispatcher = FIoDispatcher::Get();
		uint32 MissingCount = 0;

		for (const FPackageId& PackageId : Missing)
		{
			const FIoChunkId ChunkId = CreatePackageDataChunkId(PackageId);
			if (IoDispatcher.DoesChunkExist(ChunkId) == false)
			{
				UE_CLOG(MissingCount == 0, LogIoStoreOnDemand, Warning, TEXT("Failed to resolve the following chunk(s) for content handle '%s':"),
					*LexToString(Request.Args.ContentHandle));

				UE_LOG(LogIoStoreOnDemand, Warning, TEXT("\tChunkId='%s'"), *LexToString(ChunkId));
				MissingCount++;
			}
		}

		if (MissingCount > 0) 
		{
			Request.ErrorCode			= EIoErrorCode::UnknownChunkID;
			RequestState.ErrorReason	= FString::Printf(TEXT("Missing chunk(s), Count=%u, ContentHandle='%s'"),
				MissingCount, *LexToString(Request.Args.ContentHandle));

			return CompleteRequest(RequestState);
		}
	}

	if (Request.ErrorCode.load(std::memory_order_relaxed) == EIoErrorCode::Cancelled)
	{
		return CompleteRequest(RequestState);
	}

	uint64 TotalContentSize	= 0;	
	uint64 TotalInstallSize	= 0;

	// Find all chunks we need to fetch from the resolved chunk(s)
	{
		for (int32 ContainerIndex = 0; FResolvedContainerChunks& ResolvedChunks : RequestState.ResolvedChunks)
		{
			for (int32 EntryIndex : ResolvedChunks.EntryIndices)
			{
				const FOnDemandChunkEntry& Entry = ResolvedChunks.Container->ChunkEntries[EntryIndex];
				const bool bInstalled = IoStore.InstallCache->IsChunkCached(Entry.Hash);
				if (bInstalled == false)
				{
					RequestState.HttpRequestHandles.Add(FChunkHttpRequestHandle
					{
						.Handle			= nullptr,
						.ContainerIndex = ContainerIndex,
						.EntryIndex		= EntryIndex
					});
					TotalInstallSize += Entry.EncodedSize;
				}
				++RequestState.ResolvedChunkCount;
				TotalContentSize += Entry.EncodedSize;
			}
			ContainerIndex++;
		}
	}

	RequestState.Progress.TotalContentSize		= TotalContentSize;
	RequestState.Progress.TotalInstallSize		= TotalInstallSize;
	RequestState.Progress.CurrentInstallSize	= 0;
	RequestState.Priority						= Request.Args.Priority;

	if (RequestState.HttpRequestHandles.IsEmpty())
	{
		Request.ErrorCode = EIoErrorCode::Ok;
		return CompleteRequest(RequestState);
	}

	if (Request.ErrorCode.load(std::memory_order_relaxed) == EIoErrorCode::Cancelled)
	{
		return CompleteRequest(RequestState);
	}

	bool bStartDownload = false;
	{
		TUniqueLock Lock(Mutex);
		if (CurrentRequest == nullptr)
		{
			CurrentRequest	= &RequestState;
			bStartDownload	= true;
		}
		else
		{
			RequestQueue.HeapPush(&RequestState, ByInstallPriority);
		}
	}

	if (bStartDownload)
	{
		check(CurrentRequest == &RequestState);
		const bool bRemoveAlreadyCachedChunks = false;
		StartDownloadChunks(RequestState, bRemoveAlreadyCachedChunks);
	}
}

void FOnDemandContentInstaller::TryStartDownloadChunks()
{
	if (bShuttingDown.load(std::memory_order_relaxed))
	{
		return;
	}

	FInstallRequestState* NextRequest = nullptr;
	{
		TUniqueLock Lock(Mutex);
		if (CurrentRequest == nullptr && RequestQueue.IsEmpty() == false)
		{
			RequestQueue.HeapPop(NextRequest, ByInstallPriority, EAllowShrinking::No);
			CurrentRequest = NextRequest;
		}
	}

	if (NextRequest != nullptr)
	{
		InstallerPipe.Launch(
			TEXT("StartIoStoreOnDemandInstallRequest"),
			[this, NextRequest] { StartDownloadChunks(*NextRequest, /*bRemoveAlreadyCachedChunks*/ true); },
			UE::Tasks::ETaskPriority::BackgroundLow);
	}
}

void FOnDemandContentInstaller::StartDownloadChunks(FInstallRequestState& RequestState, bool bRemoveAlreadyCachedChunks)
{
	FOnDemandInternalInstallRequest& Request = *RequestState.Request;
	check(RequestState.HttpRequestHandles.IsEmpty() == false);

	if (Request.ErrorCode.load(std::memory_order_relaxed) == EIoErrorCode::Cancelled)
	{
		return CompleteRequest(RequestState);
	}

	if (bRemoveAlreadyCachedChunks)
	{
		RequestState.HttpRequestHandles.SetNum(
			Algo::RemoveIf(
				RequestState.HttpRequestHandles,
				[this, &RequestState](FChunkHttpRequestHandle& HttpRequest)
				{
					FSharedOnDemandContainer& Container		= RequestState.ResolvedChunks[HttpRequest.ContainerIndex].Container;
					const FOnDemandChunkEntry& ChunkEntry	= Container->ChunkEntries[HttpRequest.EntryIndex];

					if (IoStore.InstallCache->IsChunkCached(ChunkEntry.Hash))
					{
						RequestState.Progress.TotalInstallSize -= ChunkEntry.EncodedSize;
						return true;
					}

					return false;
				}));

		if (RequestState.HttpRequestHandles.IsEmpty())
		{
			Request.ErrorCode = EIoErrorCode::Ok;
			return CompleteRequest(RequestState);
		}
	}

	// Make sure we have enough space in the cache
	{
		TSet<FIoHash> ChunksToInstall;
		for (FChunkHttpRequestHandle& HttpRequest : RequestState.HttpRequestHandles)
		{
			FSharedOnDemandContainer& Container		= RequestState.ResolvedChunks[HttpRequest.ContainerIndex].Container;
			const FOnDemandChunkEntry& ChunkEntry	= Container->ChunkEntries[HttpRequest.EntryIndex];

			ChunksToInstall.Add(ChunkEntry.Hash);
		}

		if (FIoStatus Status = IoStore.InstallCache->Purge(MoveTemp(ChunksToInstall)); !Status.IsOk())
		{
			Request.ErrorCode			= Status.GetErrorCode();
			RequestState.ErrorReason	= Status.ToString(); 

			return CompleteRequest(RequestState);
		}
	}

	if (Request.ErrorCode.load(std::memory_order_relaxed) == EIoErrorCode::Cancelled)
	{
		return CompleteRequest(RequestState);
	}

	NotifyProgress(RequestState);

	for (FChunkHttpRequestHandle& HttpRequest : RequestState.HttpRequestHandles)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::IssueRequest);
		FSharedOnDemandContainer& Container		= RequestState.ResolvedChunks[HttpRequest.ContainerIndex].Container;
		const FOnDemandChunkEntry& ChunkEntry	= Container->ChunkEntries[HttpRequest.EntryIndex];

		HttpRequest.Handle = HttpClient.IssueRequest(
			FOnDemandChunkInfo(Container, ChunkEntry),
			FIoOffsetAndLength(),
			RequestState.Priority,
			[this, &RequestState, &HttpRequest](uint32 HttpStatusCode, FStringView ErrorReason, FIoBuffer&& Chunk)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::Callback);
				InstallerPipe.Launch(
					TEXT("ProcessIoStoreOnDemandDownloadedChunk"),
					[this, &RequestState, &HttpRequest, HttpStatusCode, ErrorReason = FString(ErrorReason), Chunk = MoveTemp(Chunk)]() mutable
					{
						ProcessDownloadedChunk(
							RequestState,
							HttpRequest,
							HttpStatusCode,
							MoveTemp(ErrorReason),
							MoveTemp(Chunk));
					},
					UE::Tasks::ETaskPriority::BackgroundLow);
			}, EHttpRequestType::Installed);
	}
	
	RequestState.bHttpRequestsIssued = true;
}

void FOnDemandContentInstaller::ProcessDownloadedChunk(
	FInstallRequestState& RequestState,
	FChunkHttpRequestHandle& HttpRequest,
	uint32 HttpStatusCode,
	FString&& ErrorReason,
	FIoBuffer&& Chunk)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FOnDemandContentInstaller::ProcessDownloadedChunk);

	FOnDemandInternalInstallRequest& Request	= *RequestState.Request;
	HttpRequest.Handle							= nullptr;
	FSharedOnDemandContainer& Container			= RequestState.ResolvedChunks[HttpRequest.ContainerIndex].Container;
	const FOnDemandChunkEntry& ChunkEntry		= Container->ChunkEntries[HttpRequest.EntryIndex];
	const FIoChunkId& ChunkId					= Container->ChunkIds[HttpRequest.EntryIndex];

	RequestState.Progress.CurrentInstallSize += ChunkEntry.EncodedSize;

	UE_LOG(LogIoStoreOnDemand, Verbose, TEXT("Install progress %.2lf/%.2lf MiB, ContentHandle=(%s), ChunkId='%s', ChunkSize=%.2lf KiB, HttpStatus=%u"),
		double(RequestState.Progress.CurrentInstallSize) / 1024.0 / 1024.0, double(RequestState.Progress.TotalInstallSize) / 1024.0 / 1024.0,
		*LexToString(Request.Args.ContentHandle), *LexToString(ChunkId), double(ChunkEntry.EncodedSize) / 1024.0, HttpStatusCode);

	if (Request.ErrorCode == EIoErrorCode::Unknown)
	{
		const bool bHttpOk = HttpStatusCode > 199 && HttpStatusCode < 300 && Chunk.GetSize() > 0;
		if (bHttpOk)
		{
			const FIoHash ChunkHash = FIoHash::HashBuffer(Chunk.GetView());

			if (ChunkEntry.Hash == ChunkHash)
			{
				if (FIoStatus Status = IoStore.InstallCache->PutChunk(MoveTemp(Chunk), ChunkHash); !Status.IsOk())
				{
					Request.ErrorCode			= Status.GetErrorCode();
					RequestState.ErrorReason	= Status.ToString();
				}
			}
			else
			{
				Request.ErrorCode			= EIoErrorCode::ReadError;
				RequestState.ErrorReason	= FString::Printf(TEXT("Hash mismatch, ChunkId='%s', ExpectedHash='%s', ActualHash='%s'"),
					*LexToString(ChunkId), *LexToString(ChunkEntry.Hash), *LexToString(ChunkHash));
			}
		}
		else
		{
			Request.ErrorCode			= EIoErrorCode::ReadError;
			RequestState.ErrorReason	= FString::Printf(TEXT("Http failure, StatusCode=%u, Reason=%s"), HttpStatusCode, *ErrorReason);
		}
	}

	NotifyProgress(RequestState);

	const bool bCompleted = ++RequestState.DownloadedChunkCount >= RequestState.HttpRequestHandles.Num();
	if (bCompleted)
	{
		if (FIoStatus Status = IoStore.InstallCache->Flush(); !Status.IsOk())
		{
			Request.ErrorCode			= Status.GetErrorCode();
			RequestState.ErrorReason	= Status.ToString();
		}
		if (Request.ErrorCode == EIoErrorCode::Unknown)
		{
			Request.ErrorCode = EIoErrorCode::Ok;
		}
		CompleteRequest(RequestState);
	}
	else if (Request.ErrorCode != EIoErrorCode::Unknown)
	{
		int32 NumCancelled = 0;
		for (FChunkHttpRequestHandle& PendingHttpRequest : RequestState.HttpRequestHandles)
		{
			if (PendingHttpRequest.Handle != nullptr)
			{
				HttpClient.CancelRequest(PendingHttpRequest.Handle);
				++NumCancelled;
			}
		}

		UE_CLOG(NumCancelled == 0, LogIoStoreOnDemand, Log, TEXT("Cancelled %d HTTP request(s) due to install error"), NumCancelled);
	}
}

void FOnDemandContentInstaller::NotifyProgress(FInstallRequestState& RequestState)
{
	FOnDemandInternalInstallRequest& Request = *RequestState.Request;

	if (!Request.OnProgress)
	{
		return;
	}

	const uint64 Cycles = FPlatformTime::Cycles64();
	const double SecondsSinceLastProgress = FPlatformTime::ToSeconds64(Cycles - RequestState.LastProgressCycles);
	if (SecondsSinceLastProgress < .25)
	{
		return;
	}
	RequestState.LastProgressCycles = Cycles;

	FOnDemandInstallProgress Progress = RequestState.Progress;
	if (EnumHasAnyFlags(Request.Args.Options, EOnDemandInstallOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[Request = RequestState.Request, Progress]()
			{
				Request->OnProgress(Progress);
			});
	}
	else
	{
		Request.OnProgress(Progress);
	}
}

void FOnDemandContentInstaller::CompleteRequest(FInstallRequestState& RequestState)
{
	using namespace UE::IoStore::Private;

	FSharedInternalInstallRequest Request = MoveTemp(RequestState.Request);
	ensure(Request->ErrorCode != EIoErrorCode::Unknown);

	// Mark all resolved chunk(s) as referenced by the content handle and notify the package store to update
	if (Request->ErrorCode == EIoErrorCode::Ok && RequestState.ResolvedChunkCount > 0)
	{
		{
			FOnDemandContentHandle& ContentHandle = Request->Args.ContentHandle;

			TUniqueLock Lock(IoStore.ContainerMutex);
			for (FResolvedContainerChunks& ResolvedChunks : RequestState.ResolvedChunks)
			{
				const FSharedOnDemandContainer& Container = ResolvedChunks.Container;
				FOnDemandChunkEntryReferences& References = Container->FindOrAddChunkEntryReferences(*ContentHandle.Handle);
				for (int32 EntryIndex : ResolvedChunks.EntryIndices)
				{
					References.Indices[EntryIndex] = true;
				}
			}
		}

		IoStore.PackageStoreBackend->NeedsUpdate(EOnDemandPackageStoreUpdateMode::ReferencedPackages);
	}

	const uint64 DurationCycles = FPlatformTime::Cycles64() - RequestState.StartTimeCycles; 
	const double CacheHitRatio	= RequestState.Progress.TotalContentSize > 0
		? double(RequestState.Progress.TotalContentSize - RequestState.Progress.TotalInstallSize) / double(RequestState.Progress.TotalContentSize)
		: 0.0;

	FOnDemandInstallResult InstallResult;
	InstallResult.Status				= Request->ErrorCode == EIoErrorCode::Ok ? FIoStatus::Ok : FIoStatus(Request->ErrorCode, RequestState.ErrorReason);
	InstallResult.Progress				= RequestState.Progress;
	InstallResult.DurationInSeconds		= FPlatformTime::ToSeconds64(DurationCycles);

	FOnDemandContentInstallerStats::OnRequestCompleted(
		RequestState.ResolvedChunkCount,
		InstallResult.Progress.TotalContentSize,
		static_cast<uint64>(RequestState.HttpRequestHandles.Num()),
		InstallResult.Progress.TotalInstallSize,
		CacheHitRatio,
		DurationCycles,
		Request->ErrorCode);

	UE_LOG(LogIoStoreOnDemand, Log, TEXT("Install request completed, Result='%s', ContentHandle=(%s), ContentSize=%.2lf MiB, InstallSize=%.2lf MiB, CacheHitRatio=%d %%, Duration=%d ms"),
		GetIoErrorText(InstallResult.Status.GetErrorCode()), *LexToString(Request->Args.ContentHandle), double(InstallResult.Progress.TotalContentSize) / 1024.0 / 1024.0,
		double(InstallResult.Progress.TotalInstallSize) / 1024.0 / 1024.0, int32(CacheHitRatio * 100), int32(InstallResult.DurationInSeconds * 1000));

	{
		UE::TUniqueLock Lock(Mutex);
		if (CurrentRequest == &RequestState)
		{
			CurrentRequest = nullptr;
		}
		RequestStateByHandle.Remove(Request); 
		RequestStateAllocator.Destroy(&RequestState);
	}

	TryStartDownloadChunks();

	FOnDemandInstallRequest::EStatus RequestStatus = FOnDemandInstallRequest::EStatus::None;
	switch (InstallResult.Status.GetErrorCode())
	{
		case EIoErrorCode::Ok:
			RequestStatus = FOnDemandInstallRequest::Ok;
			break;
		case EIoErrorCode::Cancelled:
			RequestStatus = FOnDemandInstallRequest::Cancelled;
			break;
		default:
			RequestStatus = FOnDemandInstallRequest::Error;
			break;
	}

	if (!Request->OnCompleted)
	{
		Request->Status.store(RequestStatus);
	}
	else if (EnumHasAnyFlags(Request->Args.Options, EOnDemandInstallOptions::CallbackOnGameThread))
	{
		ExecuteOnGameThread(
			UE_SOURCE_LOCATION,
			[Request, InstallResult = MoveTemp(InstallResult), RequestStatus]() mutable
			{
				FOnDemandInstallCompleted OnCompleted = MoveTemp(Request->OnCompleted);
				OnCompleted(MoveTemp(InstallResult));
				Request->Status.store(RequestStatus);
			});
	}
	else
	{
		FOnDemandInstallCompleted OnCompleted = MoveTemp(Request->OnCompleted);
		OnCompleted(MoveTemp(InstallResult));
		Request->Status.store(RequestStatus);
	}
}

void FOnDemandContentInstaller::Shutdown()
{
	bShuttingDown					= true;
	const double MaxTimeSeconds		= 10.0;
	const uint64 StartTimeCycles	= FPlatformTime::Cycles64();

	// Wait for the currently installing request to finish
	for (;;)
	{
		if (FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartTimeCycles) > MaxTimeSeconds)
		{
			UE_LOG(LogIoStoreOnDemand, Warning, TEXT("Content installer shutdown cancelled after %.2lf"), MaxTimeSeconds);
			break;
		}

		InstallerPipe.WaitUntilEmpty(FTimespan::FromSeconds(1.0));
		{
			TUniqueLock Lock(Mutex);
			if (CurrentRequest != nullptr)
			{
				continue;
			}
		}
	}

	// Cancel all remaining request(s)
	for (;;)
	{
		FInstallRequestState* RequestState = nullptr;
		{
			TUniqueLock Lock(Mutex);
			if (RequestQueue.IsEmpty() == false)
			{
				RequestQueue.HeapPop(RequestState, ByInstallPriority, EAllowShrinking::No);
			}
		}

		if (RequestState == nullptr)
		{
			break;
		}

		FOnDemandInternalInstallRequest& Request = *RequestState->Request;
		Request.ErrorCode = EIoErrorCode::Cancelled;
		CompleteRequest(*RequestState);
	}
}

} // namespace UE::IoStore
