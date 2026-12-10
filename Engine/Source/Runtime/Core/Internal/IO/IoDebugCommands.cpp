// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoDebugCommands.h"

#if !UE_BUILD_SHIPPING
#include "Async/Async.h"
#include "Async/Mutex.h"
#include "Async/UniqueLock.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoDispatcher.h"
#include "IO/IoStatus.h"
#include "Math/RandomStream.h"
#include "Misc/LazySingleton.h"

#include <atomic>

////////////////////////////////////////////////////////////////////////////////
class FIoDebugCommands final
	: public IIoDebugCommands
{
public:
					FIoDebugCommands();
					~FIoDebugCommands();
	virtual void	RegisterIoStore(const TCHAR* Name, FGetChunkIds&& GetChunkIds) override;
	virtual void 	UnregisterIoStore(const TCHAR* Name) override;

private:
	void			RunRequestTest(const TArray<FString>& Args);
	void			RunPlatformIoStressTest(const TArray<FString>& Args);

	UE::FMutex					Mutex;
	TMap<FString, FGetChunkIds>	IoStores;
	TArray<IConsoleCommand*>	Cmds;
};

////////////////////////////////////////////////////////////////////////////////
FIoDebugCommands::FIoDebugCommands()
{
	Cmds.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("io.RunRequestTest"),
			TEXT("Usage: io.RunRequestTest <BackendName> <RequestCount> [Timeout]s"),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FIoDebugCommands::RunRequestTest),
			ECVF_Default));

	Cmds.Emplace(
		IConsoleManager::Get().RegisterConsoleCommand(
			TEXT("io.PlatformIoStressTest"),
			TEXT("Usage: io.PlatformIoStressTest <BackendName> <RequestsPerIteration> <Iterations> [CancelPercent=50] [ChunkPoolSize=64] [MaxChunkKB=1024] [Seed=0]\n")
			TEXT("Fires FIoDispatcher read requests, full chunks and sub ranges, and cancels a portion of them to stress the platform I/O dispatcher."),
			FConsoleCommandWithArgsDelegate::CreateRaw(this, &FIoDebugCommands::RunPlatformIoStressTest),
			ECVF_Default));
}

FIoDebugCommands::~FIoDebugCommands()
{
	for (IConsoleCommand* Cmd : Cmds)
	{
		IConsoleManager::Get().UnregisterConsoleObject(Cmd);
	}
}

void FIoDebugCommands::RegisterIoStore(const TCHAR* Name, FGetChunkIds&& GetChunkIds)
{
	UE::TUniqueLock Lock(Mutex);
	if (ensureMsgf(!IoStores.Contains(Name), TEXT("IoStore '%s' is already registered"), Name))
	{
		IoStores.Add(Name, MoveTemp(GetChunkIds));
	}
}

void FIoDebugCommands::UnregisterIoStore(const TCHAR* Name)
{
	UE::TUniqueLock Lock(Mutex);
	IoStores.Remove(Name);
}

void FIoDebugCommands::RunRequestTest(const TArray<FString>& Args)
{
	if (Args.Num() < 2 || Args.Num() > 3)
	{
		UE_LOGF(LogIoDispatcher, Error, "Usage: io.RunRequestTest <BackendName> <RequestCount> [Timeout]s");
		return;
	}

	TArray<FIoChunkId> AllChunkIds;
	{
		UE::TUniqueLock Lock(Mutex);
		if (FGetChunkIds* GetChunkIds = IoStores.Find(Args[0]))
		{
			(*GetChunkIds)(AllChunkIds);
		}
	}

	float Timeout = -1.0;
	if (Args.Num() > 2)
	{
		Timeout = TCString<TCHAR>::Atof(*Args[2]);
	}

	TSet<FIoChunkId> UniqueChunkIds(AllChunkIds);
	AllChunkIds = UniqueChunkIds.Array();
	TConstArrayView<FIoChunkId> ChunkIds = AllChunkIds;

	if (ChunkIds.IsEmpty())
	{
		UE_LOGF(LogIoDispatcher, Error, "I/O store '%ls' failed to return any chunk IDs", *Args[0]);
		return;
	}

	struct FCtx
	{
		TArray<FIoRequest>		Requests;
		double					StartTime{0};
		std::atomic_uint64_t	ByteCount{0};
		std::atomic_uint32_t	OkCount{0};
		std::atomic_uint32_t	CancelCount{0};
		std::atomic_uint32_t	FailCount{0};
		std::atomic_bool		bDone{false};
	};

	TSharedPtr<FCtx> Ctx = MakeShared<FCtx>();
	const int32 Num = FMath::Clamp(TCString<TCHAR>::Atoi(*Args[1]), 1, ChunkIds.Num());
	TConstArrayView<FIoChunkId> ChunkIdsToRequest = ChunkIds.Left(Num);

	FIoBatch Batch;
	for (const FIoChunkId& ChunkId : ChunkIdsToRequest)
	{
		Ctx->Requests.Add(Batch.ReadWithCallback(
			ChunkId,
			FIoReadOptions(),
			IoDispatcherPriority_Medium,
			[Ctx](TIoStatusOr<FIoBuffer> Status)
			{
				const EIoErrorCode Err = Status.Status().GetErrorCode();
				switch (Err)
				{
				case EIoErrorCode::Ok:
				{
					FIoBuffer Buffer = Status.ConsumeValueOrDie();
					Ctx->OkCount.fetch_add(1);
					Ctx->ByteCount.fetch_add(Buffer.GetSize());
					break;
				}
				case EIoErrorCode::Cancelled:
					Ctx->CancelCount.fetch_add(1);
					break;
				default:
					Ctx->FailCount.fetch_add(1);
					break;
				}
			}));
	}

	UE_LOGF(LogIoDispatcher, Display, "Starting I/O request test");
	Ctx->StartTime = FPlatformTime::Seconds();
	Batch.IssueWithCallback([Ctx]()
	{
		Ctx->bDone				= true;
		const double Duration	= FPlatformTime::Seconds() - Ctx->StartTime;
		const double TotalMiB	= static_cast<double>(Ctx->ByteCount.load()) / (1024.0 * 1024.0);
		const double Rate		= Duration > 0.0 ? TotalMiB / Duration : 0.0;

		UE_LOGF(LogIoDispatcher, Display, "I/O request test completed, Duration=%.2lfs, Completed=%u, Cancelled=%u, Failed=%u, Data=%.2lf MiB, Rate=%.2lf MiB/s",
			Duration, Ctx->OkCount.load(), Ctx->CancelCount.load(), Ctx->FailCount.load(), TotalMiB, Rate);
	});

	if (Timeout > 0.0)
	{
		FTSTicker::GetCoreTicker().AddTicker(
			TEXT("IoDebugCommands"), Timeout, [Ctx, Timeout](float DeltaTime) mutable
			{
				if (Ctx->bDone.load() == false)
				{
					UE_LOGF(LogIoDispatcher, Display, "Cancelling I/O request test after %.2lfs", Timeout);
					for (FIoRequest& Req : Ctx->Requests)
					{
						Req.Cancel();
					}
				}

				return false;
			});
	}
}

////////////////////////////////////////////////////////////////////////////////
namespace UE::IoDebugCommands
{

/** State shared between the stress test thread and the I/O dispatcher callbacks. */
struct FStressTestReferenceContext
{
	TArray<FIoBuffer>			Buffers;
	TArray<EIoErrorCode>		Results;
};

struct FStressTestRequest
{
	FIoRequest					Request;
	int32						PoolIndex = 0;
	uint64						Offset = 0;
	uint64						Size = 0;
	std::atomic_uint32_t		CallbackCount{0};
	std::atomic<EIoErrorCode>	Result{EIoErrorCode::Unknown};
	std::atomic_bool			bDataMismatch{false};
	bool						bCancel = false;
	bool						bCancelDelayed = false;
};

} // namespace UE::IoDebugCommands

void FIoDebugCommands::RunPlatformIoStressTest(const TArray<FString>& Args)
{
	using namespace UE::IoDebugCommands;

	constexpr const char* Usage = "Usage: io.PlatformIoStressTest <BackendName> <RequestsPerIteration> <Iterations> [CancelPercent=50] [ChunkPoolSize=64] [MaxChunkKB=1024] [Seed=0]";
	if (Args.Num() < 3 || Args.Num() > 7)
	{
		UE_LOGF(LogIoDispatcher, Error, "%hs", Usage);
		return;
	}

	TArray<FIoChunkId> AllChunkIds;
	{
		UE::TUniqueLock Lock(Mutex);
		if (FGetChunkIds* GetChunkIds = IoStores.Find(Args[0]))
		{
			(*GetChunkIds)(AllChunkIds);
		}
	}
	{
		TSet<FIoChunkId> UniqueChunkIds(AllChunkIds);
		AllChunkIds = UniqueChunkIds.Array();
	}
	if (AllChunkIds.IsEmpty())
	{
		UE_LOGF(LogIoDispatcher, Error, "I/O store '%ls' failed to return any chunk IDs", *Args[0]);
		return;
	}

	const int32 RequestsPerIteration	= FMath::Clamp(TCString<TCHAR>::Atoi(*Args[1]), 1, 100000);
	const int32 Iterations				= FMath::Clamp(TCString<TCHAR>::Atoi(*Args[2]), 1, 100000);
	const int32 CancelPercent			= Args.Num() > 3 ? FMath::Clamp(TCString<TCHAR>::Atoi(*Args[3]), 0, 100) : 50;
	const int32 RequestedPoolSize		= Args.Num() > 4 ? FMath::Clamp(TCString<TCHAR>::Atoi(*Args[4]), 1, 4096) : 64;
	const uint64 MaxChunkSize			= uint64(Args.Num() > 5 ? FMath::Clamp(TCString<TCHAR>::Atoi(*Args[5]), 1, 32768) : 1024) * 1024;
	// The reference data of all pool chunks is kept in memory for the whole run, so bound the total
	constexpr uint64 MaxReferenceBytes	= 1024ull * 1024 * 1024;
	const int32 ChunkPoolSize			= int32(FMath::Clamp<uint64>(MaxReferenceBytes / MaxChunkSize, 1, uint64(RequestedPoolSize)));
	if (ChunkPoolSize < RequestedPoolSize)
	{
		UE_LOGF(LogIoDispatcher, Warning, "I/O stress test limiting ChunkPoolSize from %d to %d to keep the reference data below %llu MiB",
			RequestedPoolSize, ChunkPoolSize, MaxReferenceBytes / (1024 * 1024));
	}
	int32 Seed							= Args.Num() > 6 ? TCString<TCHAR>::Atoi(*Args[6]) : 0;
	if (Seed == 0)
	{
		Seed = int32(FPlatformTime::Cycles() & 0x7fffffff) | 1;
	}

	UE_LOGF(LogIoDispatcher, Display, "Starting I/O stress test, Backend='%ls', Requests=%d, Iterations=%d, CancelPercent=%d, ChunkPoolSize=%d, MaxChunkSize=%llu, Seed=%d",
		*Args[0], RequestsPerIteration, Iterations, CancelPercent, ChunkPoolSize, MaxChunkSize, Seed);

	// Run on a worker thread to avoid blocking the game thread while waiting for the requests to complete
	Async(EAsyncExecution::Thread, [ChunkIds = MoveTemp(AllChunkIds), RequestsPerIteration, Iterations, CancelPercent, ChunkPoolSize, MaxChunkSize, Seed]() mutable
	{
		constexpr double TimeoutSeconds = 60.0;
		FRandomStream Random(Seed);

		// Shuffle so that runs with different seeds exercise different chunks
		for (int32 Idx = ChunkIds.Num() - 1; Idx > 0; --Idx)
		{
			ChunkIds.Swap(Idx, Random.RandRange(0, Idx));
		}
		ChunkIds.SetNum(FMath::Min(ChunkIds.Num(), ChunkPoolSize), EAllowShrinking::No);

		// Read each candidate chunk once without any cancellation to get reference data to verify the stress test results against
		TSharedRef<FStressTestReferenceContext> ReferenceCtx = MakeShared<FStressTestReferenceContext>();
		ReferenceCtx->Buffers.SetNum(ChunkIds.Num());
		ReferenceCtx->Results.Init(EIoErrorCode::Unknown, ChunkIds.Num());
		{
			FIoBatch Batch;
			for (int32 ChunkIdx = 0; ChunkIdx < ChunkIds.Num(); ++ChunkIdx)
			{
				// Read at most one byte more than MaxChunkSize so that oversized chunks can be detected without reading them in full
				(void)Batch.ReadWithCallback(ChunkIds[ChunkIdx], FIoReadOptions(0, MaxChunkSize + 1), IoDispatcherPriority_Medium,
					[ReferenceCtx, ChunkIdx, MaxChunkSize](TIoStatusOr<FIoBuffer> Result)
					{
						ReferenceCtx->Results[ChunkIdx] = Result.Status().GetErrorCode();
						if (Result.IsOk())
						{
							FIoBuffer Buffer = Result.ConsumeValueOrDie();
							if (Buffer.GetSize() <= MaxChunkSize)
							{
								ReferenceCtx->Buffers[ChunkIdx] = MoveTemp(Buffer);
							}
						}
					});
			}

			// The event is triggered after the callback of the last request in the batch has returned
			FEvent* BatchEvent = FPlatformProcess::GetSynchEventFromPool(false);
			Batch.IssueAndTriggerEvent(BatchEvent);
			if (BatchEvent->Wait(FTimespan::FromSeconds(TimeoutSeconds)) == false)
			{
				// The event is intentionally not returned to the pool, the batch may still trigger it
				UE_LOGF(LogIoDispatcher, Error, "I/O stress test timed out reading the reference chunks");
				return;
			}
			FPlatformProcess::ReturnSynchEventToPool(BatchEvent);
		}

		TSharedRef<TArray<FIoBuffer>> Pool = MakeShared<TArray<FIoBuffer>>();
		TArray<FIoChunkId> PoolChunkIds;
		for (int32 ChunkIdx = 0; ChunkIdx < ChunkIds.Num(); ++ChunkIdx)
		{
			FIoBuffer& Buffer = ReferenceCtx->Buffers[ChunkIdx];
			if (ReferenceCtx->Results[ChunkIdx] == EIoErrorCode::Ok && Buffer.GetSize() > 0 && Buffer.GetSize() <= MaxChunkSize)
			{
				Pool->Add(MoveTemp(Buffer));
				PoolChunkIds.Add(ChunkIds[ChunkIdx]);
			}
		}
		if (Pool->IsEmpty())
		{
			UE_LOGF(LogIoDispatcher, Error, "I/O stress test found no readable chunks of size 1..%llu bytes, try a larger MaxChunkKB", MaxChunkSize);
			return;
		}
		UE_LOGF(LogIoDispatcher, Display, "I/O stress test using %d reference chunks", Pool->Num());

		const double StartTime = FPlatformTime::Seconds();
		uint64 TotalOk = 0, TotalCancelled = 0, TotalFailed = 0, TotalMismatch = 0, TotalMultiCompletion = 0, TotalTimeout = 0, TotalBytes = 0;
		uint64 TotalRequests = 0, TotalBytesRequested = 0;
		double IterationTimeMin = TNumericLimits<double>::Max(), IterationTimeMax = 0.0, IterationTimeSum = 0.0;

		for (int32 Iteration = 0; Iteration < Iterations; ++Iteration)
		{
			const double IterationStartTime = FPlatformTime::Seconds();
			TArray<TSharedRef<FStressTestRequest>> Requests;
			Requests.Reserve(RequestsPerIteration);

			FIoBatch Batch;
			for (int32 RequestIdx = 0; RequestIdx < RequestsPerIteration; ++RequestIdx)
			{
				TSharedRef<FStressTestRequest> Req = MakeShared<FStressTestRequest>();
				Req->PoolIndex	= Random.RandRange(0, Pool->Num() - 1);
				Req->Size		= (*Pool)[Req->PoolIndex].GetSize();
				if (Random.RandBool() && Req->Size > 1)
				{
					// Read a random sub range of the chunk
					Req->Offset	= uint64(Random.RandRange(0, int32(Req->Size - 1)));
					Req->Size	= uint64(Random.RandRange(1, int32(Req->Size - Req->Offset)));
				}
				Req->bCancel		= Random.RandRange(1, 100) <= CancelPercent;
				Req->bCancelDelayed	= Random.RandBool();
				Requests.Add(Req);

				Req->Request = Batch.ReadWithCallback(
					PoolChunkIds[Req->PoolIndex],
					FIoReadOptions(Req->Offset, Req->Size),
					Random.RandRange(0, 2) == 0 ? IoDispatcherPriority_Low : IoDispatcherPriority_Medium,
					[Req, Pool](TIoStatusOr<FIoBuffer> Result)
					{
						if (Req->CallbackCount.fetch_add(1) > 0)
						{
							return;
						}
						const EIoErrorCode ErrorCode = Result.Status().GetErrorCode();
						if (ErrorCode == EIoErrorCode::Ok)
						{
							const FIoBuffer Buffer = Result.ConsumeValueOrDie();
							const FIoBuffer& Reference = (*Pool)[Req->PoolIndex];
							if (Buffer.GetSize() != Req->Size || FMemory::Memcmp(Buffer.GetData(), Reference.GetData() + Req->Offset, Req->Size) != 0)
							{
								Req->bDataMismatch = true;
							}
						}
						Req->Result = ErrorCode;
					});
			}

			// The event is triggered after the callbacks of all requests in the batch have returned
			FEvent* BatchEvent = FPlatformProcess::GetSynchEventFromPool(false);
			Batch.IssueAndTriggerEvent(BatchEvent);

			// Cancel some requests right away, while they're most likely still queued
			for (const TSharedRef<FStressTestRequest>& Req : Requests)
			{
				if (Req->bCancel && Req->bCancelDelayed == false)
				{
					Req->Request.Cancel();
				}
			}

			// Cancel the rest after a short delay, when requests are in flight or have completed
			FPlatformProcess::SleepNoStats(float(Random.FRandRange(0.0, 0.002)));
			for (const TSharedRef<FStressTestRequest>& Req : Requests)
			{
				if (Req->bCancel && Req->bCancelDelayed)
				{
					Req->Request.Cancel();
				}
			}

			// Wait for all callbacks
			if (BatchEvent->Wait(FTimespan::FromSeconds(TimeoutSeconds)) == false)
			{
				// The event is intentionally not returned to the pool, the batch may still trigger it
				uint64 Incomplete = 0;
				for (const TSharedRef<FStressTestRequest>& Req : Requests)
				{
					Incomplete += Req->CallbackCount.load() == 0 ? 1 : 0;
				}
				UE_LOGF(LogIoDispatcher, Error, "Aborting I/O stress test, the batch did not complete within %.0lfs, Iteration=%d, IncompleteRequests=%llu",
					TimeoutSeconds, Iteration, Incomplete);
				return;
			}
			FPlatformProcess::ReturnSynchEventToPool(BatchEvent);

			uint64 Ok = 0, Cancelled = 0, Failed = 0, Mismatch = 0, MultiCompletion = 0, Timeout = 0;
			for (const TSharedRef<FStressTestRequest>& Req : Requests)
			{
				const uint32 CompletionCount = Req->CallbackCount.load();
				if (CompletionCount == 0)
				{
					UE_LOGF(LogIoDispatcher, Error, "I/O stress test request never invoked its callback, Iteration=%d, Request=%p", Iteration, &Req.Get());
					++Timeout;
					continue;
				}
				if (CompletionCount > 1)
				{
					UE_LOGF(LogIoDispatcher, Error, "I/O stress test request completed %u times, Iteration=%d, Request=%p", CompletionCount, Iteration, &Req.Get());
					++MultiCompletion;
				}

				TotalBytesRequested += Req->Size;

				const EIoErrorCode Result = Req->Result.load();
				if (Result == EIoErrorCode::Ok)
				{
					++Ok;
					TotalBytes += Req->Size;
				}
				else if (Result == EIoErrorCode::Cancelled && Req->bCancel)
				{
					++Cancelled;
				}
				else
				{
					UE_LOGF(LogIoDispatcher, Error, "I/O stress test request failed, Iteration=%d, Request=%p, ErrorCode=%ls", Iteration, &Req.Get(), GetIoErrorText(Result));
					++Failed;
				}
				if (Req->bDataMismatch)
				{
					UE_LOGF(LogIoDispatcher, Error, "I/O stress test data mismatch, Iteration=%d, Request=%p, Chunk=%d, Offset=%llu, Size=%llu",
						Iteration, &Req.Get(), Req->PoolIndex, Req->Offset, Req->Size);
					++Mismatch;
				}
			}

			UE_LOGF(LogIoDispatcher, Display, "I/O stress test iteration %d/%d, Ok=%llu, Cancelled=%llu, Failed=%llu, Mismatch=%llu, MultiCompletion=%llu, Timeout=%llu",
				Iteration + 1, Iterations, Ok, Cancelled, Failed, Mismatch, MultiCompletion, Timeout);

			const double IterationTime = FPlatformTime::Seconds() - IterationStartTime;
			IterationTimeMin = FMath::Min(IterationTimeMin, IterationTime);
			IterationTimeMax = FMath::Max(IterationTimeMax, IterationTime);
			IterationTimeSum += IterationTime;

			TotalRequests += Requests.Num();
			TotalOk += Ok;
			TotalCancelled += Cancelled;
			TotalFailed += Failed;
			TotalMismatch += Mismatch;
			TotalMultiCompletion += MultiCompletion;
			TotalTimeout += Timeout;

			if (Timeout > 0)
			{
				UE_LOGF(LogIoDispatcher, Error, "Aborting I/O stress test, %llu requests timed out", Timeout);
				return;
			}
		}

		const bool bPassed = TotalFailed == 0 && TotalMismatch == 0 && TotalMultiCompletion == 0 && TotalTimeout == 0;
		const double TotalTime		= FPlatformTime::Seconds() - StartTime;
		const double MiBRead		= double(TotalBytes) / (1024.0 * 1024.0);
		const double MiBRequested	= double(TotalBytesRequested) / (1024.0 * 1024.0);
		const double CancelPercentage = TotalRequests > 0 ? 100.0 * double(TotalCancelled) / double(TotalRequests) : 0.0;

		UE_LOGF(LogIoDispatcher, Display, "I/O stress test summary: %ls", bPassed ? TEXT("PASSED") : TEXT("FAILED"));
		UE_LOGF(LogIoDispatcher, Display, "  Time:       Total=%.3lfs, Iterations=%d, PerIteration Avg=%.1lfms Min=%.1lfms Max=%.1lfms",
			TotalTime, Iterations, 1000.0 * IterationTimeSum / Iterations, 1000.0 * IterationTimeMin, 1000.0 * IterationTimeMax);
		UE_LOGF(LogIoDispatcher, Display, "  Requests:   Total=%llu, Ok=%llu, Cancelled=%llu (%.1lf%%), Failed=%llu",
			TotalRequests, TotalOk, TotalCancelled, CancelPercentage, TotalFailed);
		UE_LOGF(LogIoDispatcher, Display, "  Data:       Requested=%.2lf MiB, Read=%.2lf MiB (completed requests), Rate=%.2lf MiB/s, %.0lf requests/s",
			MiBRequested, MiBRead, TotalTime > 0.0 ? MiBRead / TotalTime : 0.0, TotalTime > 0.0 ? double(TotalRequests) / TotalTime : 0.0);
		UE_LOGF(LogIoDispatcher, Display, "  Errors:     Mismatch=%llu, MultiCompletion=%llu, Timeout=%llu",
			TotalMismatch, TotalMultiCompletion, TotalTimeout);
	});
}

////////////////////////////////////////////////////////////////////////////////
IIoDebugCommands& IIoDebugCommands::Get()
{
	return TLazySingleton<FIoDebugCommands>::Get();
}

#endif //!UE_BUILD_SHIPPING
