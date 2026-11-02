// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatformIoDispatcher.h"
#include "IoDispatcherFileBackend.h"
#include "Async/AsyncFileHandle.h"
#include "HAL/Event.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/RunnableThread.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeLock.h"

//PRAGMA_DISABLE_OPTIMIZATION

bool GIoDispatcherCullCancelledReadRequests = true;
static FAutoConsoleVariableRef CVar_IoDispatcherCullCancelledReadRequests(
	TEXT("s.IoDispatcherCullCancelledReadRequests"),
	GIoDispatcherCullCancelledReadRequests,
	TEXT("Process cancelled file read requests before starting I/O.")
	TEXT("This can prevent the I/O dispatcher thread to stall due to the request queue getting too big.")
);

TRACE_DECLARE_INT_COUNTER_EXTERN(IoDispatcherFileBackendSequentialReads);
TRACE_DECLARE_INT_COUNTER_EXTERN(IoDispatcherFileBackendForwardSeeks);
TRACE_DECLARE_INT_COUNTER_EXTERN(IoDispatcherFileBackendBackwardSeeks);
TRACE_DECLARE_INT_COUNTER_EXTERN(IoDispatcherFileBackendSwitchContainerSeeks);
TRACE_DECLARE_MEMORY_COUNTER_EXTERN(IoDispatcherFileBackendTotalSeekDistance);
TRACE_DECLARE_INT_COUNTER_EXTERN(IoDispatcherFileBackendFileSystemRequests);
TRACE_DECLARE_MEMORY_COUNTER_EXTERN(IoDispatcherFileBackendFileSystemTotalBytesRead);

FGenericFileIoStoreEventQueue::FGenericFileIoStoreEventQueue()
	: ServiceEvent(FPlatformProcess::GetSynchEventFromPool())
{
}

FGenericFileIoStoreEventQueue::~FGenericFileIoStoreEventQueue()
{
	FPlatformProcess::ReturnSynchEventToPool(ServiceEvent);
}

void FGenericFileIoStoreEventQueue::ServiceNotify()
{
	ServiceEvent->Trigger();
}

void FGenericFileIoStoreEventQueue::ServiceWait()
{
	ServiceEvent->Wait();
}

#if PLATFORM_HTML5
// w190 (w186 start-up plan S5.1, the shader preload waits): the containers are WasmFS fetch-backed files. WasmFS holds a file's
// lock through a whole read, its fetch included, and the reader thread reads one block at a time, so every 1 MiB chunk the fetch
// backend had not fetched yet cost one serial round trip through sw.js (EMA w189-replay: 47-74 "blocking wait for shader preload"
// lines of 6-7 ms on a cold load, each a shader group read alone). A container the page's manifest names is read here with HTTP
// range fetches from a worker of its own (its event loop runs the promises): up to -WebIoRangeReads=<n> (16) reads in flight,
// contiguous ones in one fetch. A read that fails is read from the file as before; -NoWebIoRangeReads: every read from the file
#include "HTML5Startup.h"
#include "CoreGlobals.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include <emscripten/emscripten.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <atomic>

// Starts one fetch per range on the calling thread (the range reader's worker) and returns; each range's bytes go to its
// destinations in order, its result (1 read, -1 failed) to Results, and the last one to settle sets *State to 1 and wakes the
// waiter. Addresses are passed as doubles, so the same code runs on wasm32 and wasm64. A Generation that moved on (the waiter
// gave up) leaves the destinations alone
EM_JS(void, HTML5IoStore_FetchRanges, (double Ranges, int NumRanges, double Dests, double Results, double State, double Generation, int Expected), {
	var Memory = function() { return (typeof wasmMemory !== "undefined") ? wasmMemory.buffer : HEAPU8.buffer; };
	var Spec = new Float64Array(Memory(), Ranges, NumRanges * 5).slice();
	var Left = NumRanges;
	var Settle = function(Index, bOk) {
		new Int32Array(Memory(), Results, NumRanges)[Index] = bOk ? 1 : -1;
		if (--Left === 0) {
			var Flag = new Int32Array(Memory(), State, 1);
			Atomics.store(Flag, 0, 1);
			Atomics.notify(Flag, 0);
		}
	};
	var Start = function(Index) {
		var Url = UTF8ToString(Spec[Index * 5]);
		var Offset = Spec[Index * 5 + 1], Size = Spec[Index * 5 + 2], First = Spec[Index * 5 + 3], Count = Spec[Index * 5 + 4];
		fetch(Url, { headers: { "Range": "bytes=" + Offset + "-" + (Offset + Size - 1) } }).then(function(Response) {
			if (Response.status !== 206) {
				if (Response.body) Response.body.cancel();
				throw new Error("status " + Response.status);
			}
			return Response.arrayBuffer();
		}).then(function(Data) {
			if (Data.byteLength !== Size) throw new Error("got " + Data.byteLength + " of " + Size + " bytes");
			if (Atomics.load(new Int32Array(Memory(), Generation, 1), 0) !== Expected) return Settle(Index, false);
			var Targets = new Float64Array(Memory(), Dests, (First + Count) * 2);
			var Heap = new Uint8Array(Memory());
			var At = 0;
			for (var Dest = First; Dest < First + Count; ++Dest) {
				var DestSize = Targets[Dest * 2 + 1];
				Heap.set(new Uint8Array(Data, At, DestSize), Targets[Dest * 2]);
				At += DestSize;
			}
			Settle(Index, true);
		}).catch(function(Failure) {
			console.warn("LogIoDispatcher: range read " + Url + " " + Offset + "+" + Size + " failed (" + Failure + "); read from the file");
			Settle(Index, false);
		});
	};
	for (var Index = 0; Index < NumRanges; ++Index) Start(Index);
});

namespace UE::HTML5IoStore
{
	/** One fetch: [Offset, Offset + Size) of the URL at Url (a UTF-8 string), scattered to NumDests destinations from FirstDest */
	struct FRange { double Url; double Offset; double Size; double FirstDest; double NumDests; };
	struct FDest { double Address; double Size; };

	struct FBatch
	{
		TArray<FRange> Ranges;
		TArray<FDest> Dests;
		TArray<int32> Results;
		std::atomic<int32> State{0};
	};

	std::atomic<int32> GGeneration{0};
	std::atomic<int32> GReaderReady{0};
	pthread_t GReader;
	int32 GMaxInFlight = 16;
	bool GDisabled = false;

	void* ReaderMain(void*)
	{
		GReaderReady.store(1);
		emscripten_exit_with_live_runtime();   // stays in its event loop, where the fetches' promises settle (no return)
	}

	/** The range reader's worker, started once; false when range reads are off or the worker did not start */
	bool IsEnabled()
	{
		static const bool bEnabled = []()
		{
			if (FHTML5Startup::IsNode() || FParse::Param(FCommandLine::Get(), TEXT("NoWebIoRangeReads"))) return false;
			FParse::Value(FCommandLine::Get(), TEXT("WebIoRangeReads="), GMaxInFlight);
			if (GMaxInFlight < 2) return false;
			if (pthread_create(&GReader, nullptr, &ReaderMain, nullptr) != 0)
			{
				UE_LOGF(LogIoDispatcher, Warning, "HTML5 range reads off: the reader worker did not start");
				return false;
			}
			// (a worker the pool lacks is made by the browser main thread, asynchronously)
			const double StartS = FPlatformTime::Seconds();
			while (GReaderReady.load() == 0)
			{
				if (FPlatformTime::Seconds() - StartS > 10.0)
				{
					UE_LOGF(LogIoDispatcher, Warning, "HTML5 range reads off: the reader worker had not started after 10 s");
					return false;
				}
				FPlatformProcess::SleepNoStats(0.001f);
			}
			UE_LOGF(LogIoDispatcher, Display, "HTML5 range reads: up to %d in flight (-WebIoRangeReads=<n>, -NoWebIoRangeReads)", GMaxInFlight);
			return true;
		}();
		return bEnabled && !GDisabled;
	}

	void RunOnReader(void* Arg)
	{
		FBatch& Batch = *static_cast<FBatch*>(Arg);
		HTML5IoStore_FetchRanges(double(UPTRINT(Batch.Ranges.GetData())), Batch.Ranges.Num(), double(UPTRINT(Batch.Dests.GetData())),
			double(UPTRINT(Batch.Results.GetData())), double(UPTRINT(&Batch.State)), double(UPTRINT(&GGeneration)), GGeneration.load());
	}

	/** Fetches the batch's ranges at once and waits for all of them; false when it could not run them (every result then -1) */
	bool Run(FBatch& Batch)
	{
		Batch.Results.Init(0, Batch.Ranges.Num());
		Batch.State.store(0);
		if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), GReader, &RunOnReader, &Batch))
		{
			Batch.Results.Init(-1, Batch.Ranges.Num());
			return false;
		}
		const double StartS = FPlatformTime::Seconds();
		while (Batch.State.load() == 0)
		{
			emscripten_futex_wait(&Batch.State, 0, 1000.0);
			if (Batch.State.load() == 0 && FPlatformTime::Seconds() - StartS > 20.0)
			{
				// Late answers find the generation moved on and leave the buffers alone
				GGeneration.fetch_add(1);
				GDisabled = true;
				UE_LOGF(LogIoDispatcher, Error, "HTML5 range reads: %d fetches unanswered after 20 s; read from the files from now on", Batch.Ranges.Num());
				Batch.Results.Init(-1, Batch.Ranges.Num());
				return false;
			}
		}
		return true;
	}

	/** The slowest reads of a load, for the start-up A/B (-NoWebIoRangeReads shows the file's) */
	std::atomic<int32> GLoggedReads{0};
	constexpr int32 MaxLoggedReads = 300;
}
#endif

FGenericFileIoStoreImpl::FGenericFileIoStoreImpl()
{
}

FGenericFileIoStoreImpl::~FGenericFileIoStoreImpl()
{
}

bool FGenericFileIoStoreImpl::OpenContainer(const TCHAR* ContainerFilePath, uint64& ContainerFileHandle, uint64& ContainerFileSize)
{
	IPlatformFile* Ipf = nullptr;
	if (UE::IsUsingZenPakFileStreaming())
	{
		Ipf = &FPlatformFileManager::Get().GetPlatformFile();
	}
	else
	{
		Ipf = &IPlatformFile::GetPlatformPhysical();
	}

	const int64 FileSize = Ipf->FileSize(ContainerFilePath);
	if (FileSize < 0)
	{
		return false;
	}
	IFileHandle* FileHandle = Ipf->OpenReadNoBuffering(ContainerFilePath);
	if (!FileHandle)
	{
		return false;
	}
	ContainerFileHandle = reinterpret_cast<UPTRINT>(FileHandle);
	ContainerFileSize = uint64(FileSize);
#if PLATFORM_HTML5
	FString Url;
	if (UE::HTML5IoStore::IsEnabled() && FHTML5Startup::GetFetchUrl(*Ipf->ConvertToAbsolutePathForExternalAppForRead(ContainerFilePath), Url))
	{
		FScopeLock _(&RangeUrlsCritical);
		RangeUrls.Add(ContainerFileHandle, MoveTemp(Url));
	}
	UE_LOGF(LogIoDispatcher, Display, "HTML5 container %ls: %s", ContainerFilePath, RangeUrls.Contains(ContainerFileHandle) ? "range reads" : "file reads");
#endif
	return true;
}

void FGenericFileIoStoreImpl::CloseContainer(uint64 ContainerFileHandle)
{
	check(ContainerFileHandle);
#if PLATFORM_HTML5
	{
		FScopeLock _(&RangeUrlsCritical);
		RangeUrls.Remove(ContainerFileHandle);
	}
#endif
	IFileHandle* FileHandle = reinterpret_cast<IFileHandle*>(ContainerFileHandle);
	delete FileHandle;
}

#if PLATFORM_HTML5
void FGenericFileIoStoreImpl::ReadFromFile(FFileIoStoreReadRequest* Request)
{
	IFileHandle* FileHandle = reinterpret_cast<IFileHandle*>(static_cast<UPTRINT>(Request->ContainerFilePartition->FileHandle));
	Stats->OnFilesystemReadStarted(Request);
	TRACE_CPUPROFILER_EVENT_SCOPE(ReadBlockFromFile);
	const double StartS = FPlatformTime::Seconds();
	Request->bFailed = true;
	int32 RetryCount = 0;
	while (RetryCount++ < 10)
	{
		if (!FileHandle->Seek(Request->Offset))
		{
			UE_LOGF(LogIoDispatcher, Warning, "Failed seeking to offset %lld (Retries: %d)", Request->Offset, (RetryCount - 1));
			continue;
		}
		if (!FileHandle->Read(Request->Buffer->Memory, Request->Size))
		{
			UE_LOGF(LogIoDispatcher, Warning, "Failed reading %lld bytes at offset %lld (Retries: %d)", Request->Size, Request->Offset, (RetryCount - 1));
			continue;
		}
		Request->bFailed = false;
		Stats->OnFilesystemReadCompleted(Request);
		BlockCache->Store(Request);
		break;
	}
	// A read that waited on a fetch (the fetch backend's 1 MiB chunks): offset, size and time, for the start-up A/B
	const double Ms = (FPlatformTime::Seconds() - StartS) * 1000.0;
	if (Ms >= 2.0 && UE::HTML5IoStore::GLoggedReads.fetch_add(1) < UE::HTML5IoStore::MaxLoggedReads)
	{
		UE_LOGF(LogIoDispatcher, Display, "HTML5_IO_READ file %.2f ms: %ls offset %llu (MiB %llu) %llu bytes, priority %d, at %.3f s",
			Ms, *FPaths::GetCleanFilename(Request->ContainerFilePartition->FilePath), Request->Offset, Request->Offset >> 20, Request->Size,
			Request->Priority, FPlatformTime::Seconds() - GStartTime);
	}
}

bool FGenericFileIoStoreImpl::StartRangeReads(FFileIoStoreRequestQueue& RequestQueue, FFileIoStoreReadRequest* FirstRequest)
{
	using namespace UE::HTML5IoStore;
	struct FRead { FFileIoStoreReadRequest* Request; FString Url; };   // (a copy: a container mounted meanwhile may move the map)
	TArray<FRead, TInlineAllocator<64>> Reads;
	TArray<FFileIoStoreReadRequest*, TInlineAllocator<64>> Done;
	{
		FScopeLock _(&RangeUrlsCritical);
		const FString* Url = RangeUrls.Find(FirstRequest->ContainerFilePartition->FileHandle);
		if (!Url)
		{
			return false;
		}
		check(!FirstRequest->ImmediateScatter.Request);
		FirstRequest->Buffer = AcquiredBuffer;
		AcquiredBuffer = nullptr;
		Reads.Add({ FirstRequest, *Url });
		// The requests queued behind it, while buffers last (the queue gives them by priority, then offset)
		while (Reads.Num() < GMaxInFlight)
		{
			FFileIoStoreBuffer* Buffer = BufferAllocator->AllocBuffer();
			if (!Buffer)
			{
				break;
			}
			FFileIoStoreReadRequest* Request = RequestQueue.Pop();
			if (!Request)
			{
				BufferAllocator->FreeBuffer(Buffer);
				break;
			}
			if (Request->bCancelled | Request->bFailed)
			{
				BufferAllocator->FreeBuffer(Buffer);
				Done.Add(Request);
				continue;
			}
			check(!Request->ImmediateScatter.Request);
			Request->Buffer = Buffer;
			const FString* RequestUrl = RangeUrls.Find(Request->ContainerFilePartition->FileHandle);
			Reads.Add({ Request, RequestUrl ? *RequestUrl : FString() });
		}
	}

	FBatch Batch;
	TArray<TArray<ANSICHAR>, TInlineAllocator<4>> UrlTexts;
	TArray<FString, TInlineAllocator<4>> UrlKeys;
	TArray<FFileIoStoreReadRequest*, TInlineAllocator<64>> Fetched, FromFile;
	Reads.StableSort([](const FRead& A, const FRead& B)
	{
		const int32 Order = A.Url.Compare(B.Url);
		return Order != 0 ? Order < 0 : A.Request->Offset < B.Request->Offset;
	});
	for (const FRead& Read : Reads)
	{
		FFileIoStoreReadRequest* Request = Read.Request;
		if (BlockCache->Read(Request))
		{
			Done.Add(Request);
			continue;
		}
		if (Read.Url.IsEmpty())
		{
			FromFile.Add(Request);   // a container read from its file (not in the manifest)
			continue;
		}
		int32 UrlIndex = UrlKeys.Find(Read.Url);
		if (UrlIndex == INDEX_NONE)
		{
			UrlIndex = UrlKeys.Add(Read.Url);
			const FTCHARToUTF8 Text(*Read.Url);
			UrlTexts.AddDefaulted_GetRef().Append(reinterpret_cast<const ANSICHAR*>(Text.Get()), Text.Length() + 1);
		}
		Stats->OnFilesystemReadStarted(Request);
		Request->bFailed = true;
		// Contiguous reads of one container share a fetch, up to 4 MiB
		FRange* Last = Batch.Ranges.IsEmpty() ? nullptr : &Batch.Ranges.Last();
		const double UrlAddress = double(UPTRINT(UrlTexts[UrlIndex].GetData()));
		if (Last && Last->Url == UrlAddress && uint64(Last->Offset + Last->Size) == Request->Offset && Last->Size + double(Request->Size) <= double(4 << 20))
		{
			Last->Size += double(Request->Size);
			Last->NumDests += 1.0;
		}
		else
		{
			Batch.Ranges.Add({ UrlAddress, double(Request->Offset), double(Request->Size), double(Batch.Dests.Num()), 1.0 });
		}
		Batch.Dests.Add({ double(UPTRINT(Request->Buffer->Memory)), double(Request->Size) });
		Fetched.Add(Request);
	}

	if (!Batch.Ranges.IsEmpty())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ReadBlocksFromRanges);
		const double StartS = FPlatformTime::Seconds();
		Run(Batch);
		const double Ms = (FPlatformTime::Seconds() - StartS) * 1000.0;
		int32 DestIndex = 0, FailedRanges = 0;
		for (int32 RangeIndex = 0; RangeIndex < Batch.Ranges.Num(); ++RangeIndex)
		{
			const bool bOk = Batch.Results[RangeIndex] > 0;
			FailedRanges += bOk ? 0 : 1;
			for (int32 Dest = 0; Dest < int32(Batch.Ranges[RangeIndex].NumDests); ++Dest, ++DestIndex)
			{
				FFileIoStoreReadRequest* Request = Fetched[DestIndex];
				if (bOk)
				{
					Request->bFailed = false;
					Stats->OnFilesystemReadCompleted(Request);
					BlockCache->Store(Request);
					Done.Add(Request);
				}
				else
				{
					FromFile.Add(Request);
				}
			}
		}
		if (Ms >= 2.0 && GLoggedReads.fetch_add(1) < MaxLoggedReads)
		{
			double Bytes = 0.0;
			for (const FDest& Dest : Batch.Dests)
			{
				Bytes += Dest.Size;
			}
			UE_LOGF(LogIoDispatcher, Display, "HTML5_IO_READ ranges %.2f ms: %d reads in %d fetches (%d failed), %.2f MB, first %ls offset %llu (MiB %llu), at %.3f s",
				Ms, Fetched.Num(), Batch.Ranges.Num(), FailedRanges, Bytes / 1e6, *FPaths::GetCleanFilename(Fetched[0]->ContainerFilePartition->FilePath),
				Fetched[0]->Offset, Fetched[0]->Offset >> 20, FPlatformTime::Seconds() - GStartTime);
		}
	}
	for (FFileIoStoreReadRequest* Request : FromFile)
	{
		ReadFromFile(Request);
		Done.Add(Request);
	}
	{
		FScopeLock _(&CompletedRequestsCritical);
		for (FFileIoStoreReadRequest* Request : Done)
		{
			CompletedRequests.Add(Request);
		}
	}
	WakeUpDispatcherThreadDelegate->Execute();
	return true;
}
#endif

bool FGenericFileIoStoreImpl::StartRequests(FFileIoStoreRequestQueue& RequestQueue)
{
	if (GIoDispatcherCullCancelledReadRequests)
	{
		TArray<FFileIoStoreReadRequest*> Cancelled;
		RequestQueue.PopCancelled(Cancelled);
		if (!Cancelled.IsEmpty())
		{
			{
				FScopeLock _(&CompletedRequestsCritical);
				for (FFileIoStoreReadRequest* Request : Cancelled)
				{
					CompletedRequests.Add(Request);
				}
			}
			WakeUpDispatcherThreadDelegate->Execute();
		}
	}

	if (!AcquiredBuffer)
	{
		AcquiredBuffer = BufferAllocator->AllocBuffer();
		if (!AcquiredBuffer)
		{
			return false;
		}
	}

	FFileIoStoreReadRequest* NextRequest = RequestQueue.Pop();
	if (!NextRequest)
	{
		return false;
	}

	if (NextRequest->bCancelled | NextRequest->bFailed)
	{
		{
			FScopeLock _(&CompletedRequestsCritical);
			CompletedRequests.Add(NextRequest);
		}
		WakeUpDispatcherThreadDelegate->Execute();
		return true;
	}

#if PLATFORM_HTML5
	if (UE::HTML5IoStore::IsEnabled() && StartRangeReads(RequestQueue, NextRequest))
	{
		return true;
	}
	check(!NextRequest->ImmediateScatter.Request);
	NextRequest->Buffer = AcquiredBuffer;
	AcquiredBuffer = nullptr;
	if (!BlockCache->Read(NextRequest))
	{
		ReadFromFile(NextRequest);
	}
#else
	uint8* Dest;
	check(!NextRequest->ImmediateScatter.Request);
	
	NextRequest->Buffer = AcquiredBuffer;
	AcquiredBuffer = nullptr;
	Dest = NextRequest->Buffer->Memory;

	if (!BlockCache->Read(NextRequest))
	{
		IFileHandle* FileHandle = reinterpret_cast<IFileHandle*>(static_cast<UPTRINT>(NextRequest->ContainerFilePartition->FileHandle));
		 
		Stats->OnFilesystemReadStarted(NextRequest);
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(ReadBlockFromFile);
			NextRequest->bFailed = true;
			int32 RetryCount = 0;
			while (RetryCount++ < 10)
			{
				if (!FileHandle->Seek(NextRequest->Offset))
				{
					UE_LOGF(LogIoDispatcher, Warning, "Failed seeking to offset %lld (Retries: %d)", NextRequest->Offset, (RetryCount - 1));
					continue;
				}
				if (!FileHandle->Read(Dest, NextRequest->Size))
				{
					UE_LOGF(LogIoDispatcher, Warning, "Failed reading %lld bytes at offset %lld (Retries: %d)", NextRequest->Size, NextRequest->Offset, (RetryCount - 1));
					continue;
				}
				NextRequest->bFailed = false;
				Stats->OnFilesystemReadCompleted(NextRequest);
				BlockCache->Store(NextRequest);
				break;
			}
		}
	}
#endif
	{
		FScopeLock _(&CompletedRequestsCritical);
		CompletedRequests.Add(NextRequest);
	}
	WakeUpDispatcherThreadDelegate->Execute();
	return true;
}

void FGenericFileIoStoreImpl::GetCompletedRequests(FFileIoStoreReadRequestList& OutRequests)
{
	FScopeLock _(&CompletedRequestsCritical);
	OutRequests.AppendSteal(CompletedRequests);
}
