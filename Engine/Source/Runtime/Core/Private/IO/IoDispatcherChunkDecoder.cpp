// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoDispatcherChunkDecoder.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CountersTrace.h"

namespace UE
{

TRACE_DECLARE_INT_COUNTER(ChunkDecoderQueueCount, TEXT("IoDispatcher/ChunkDecoderQueueCount"));
TRACE_DECLARE_INT_COUNTER(AvailableChunkDecoderWorkerCount, TEXT("IoDispatcher/AvailableChunkDecoderWorkerCount"));

void FIoDispatcherChunkBlockDecoder::Enqueue(FIoChunkBlockDecodeRequest&& DecodeRequest)
{
	check(DecodeRequest.IsValid());

	bool bLaunchWorker	= false;
	bool bExecuteInline = false;
	{
		UE::TUniqueLock Lock(Mutex);
		if (bShuttingDown)
		{
			bExecuteInline = true;
		}
		else
		{
			QueueEntries.AddTail(QueueEntryAllocator.Construct(MoveTemp(DecodeRequest)));
			TRACE_COUNTER_INCREMENT(ChunkDecoderQueueCount);

			if (bLaunchWorker = ActiveWorkerCount < MaxWorkerCount; bLaunchWorker)
			{
				++ActiveWorkerCount;
				TRACE_COUNTER_DECREMENT(AvailableChunkDecoderWorkerCount);
			}
		}
	}

	if (bLaunchWorker)
	{
		LaunchWorker();
	}
	else if (bExecuteInline)
	{
		ProcessDecodeRequest(MoveTemp(DecodeRequest));
	}
	else if (IsOversubscribed())
	{
		ExecuteDecodeRequestsWhileOversubscribed();
	}
}

bool FIoDispatcherChunkBlockDecoder::IsOversubscribed() const
{
	return LowLevelTasks::FScheduler::Get().IsOversubscriptionLimitReached(TaskPriority);
}

void FIoDispatcherChunkBlockDecoder::Initialize(int32 InMaxWorkerCount, int32 InMaxConsecutiveDecodeJobs, UE::Tasks::ETaskPriority InTaskPriority)
{
	MaxWorkerCount				= FMath::Clamp(InMaxWorkerCount, 1, 16);
	MaxConsecutiveDecodeJobs	= FMath::Clamp(InMaxConsecutiveDecodeJobs, 1, 16);
	TaskPriority				= InTaskPriority;

	TRACE_COUNTER_SET(AvailableChunkDecoderWorkerCount, MaxWorkerCount);
}

void FIoDispatcherChunkBlockDecoder::ExecuteDecodeRequestsWhileOversubscribed()
{
	while (IsOversubscribed())
	{
		if (TryExecuteDecodeRequest() == false)
		{
			break;
		}
	}
}

bool FIoDispatcherChunkBlockDecoder::WaitForIdle(double TimeoutSeconds)
{
	const double EndTime = FPlatformTime::Seconds() + FMath::Clamp(TimeoutSeconds, 1.0, 10.0);
	{
		UE::TUniqueLock Lock(Mutex);
		bShuttingDown = true;
	}

	for (;;)
	{
		const bool bExecuted = TryExecuteDecodeRequest();
		if (bExecuted == false)
		{
			bool bHasActiveWorkers = false;
			{
				UE::TUniqueLock Lock(Mutex);
				bHasActiveWorkers = ActiveWorkerCount > 0;
			}

			if (bHasActiveWorkers == false && RunningTaskCount.load(std::memory_order_acquire) == 0)
			{
				return true;
			}
		}

		if (FPlatformTime::Seconds() >= EndTime)
		{
			return false;
		}

		if (bExecuted == false)
		{
			FPlatformProcess::YieldThread();
		}
	}
}

bool FIoDispatcherChunkBlockDecoder::TryExecuteDecodeRequest()
{
	FIoChunkBlockDecodeRequest DecodeRequest;
	{
		UE::TUniqueLock Lock(Mutex);
		if (TryDequeueDecodeRequest(DecodeRequest) == false)
		{
			return false;
		}
	}

	ProcessDecodeRequest(MoveTemp(DecodeRequest));

	return true;
}

bool FIoDispatcherChunkBlockDecoder::TryDequeueDecodeRequest(FIoChunkBlockDecodeRequest& OutDecodeRequest)
{
	FQueueEntry* QueueEntry = QueueEntries.PopHead();
	if (QueueEntry == nullptr)
	{
		return false;
	}

	OutDecodeRequest = MoveTemp(QueueEntry->Request);
	QueueEntryAllocator.Destroy(QueueEntry);
	TRACE_COUNTER_DECREMENT(ChunkDecoderQueueCount);
	check(OutDecodeRequest.IsValid());

	return true;
}

void FIoDispatcherChunkBlockDecoder::ProcessDecodeRequest(FIoChunkBlockDecodeRequest&& DecodeRequest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IoDispatcherDecodeBlock);
	FIoChunkBlockDecodeResult DecodeResult = FIoChunkEncoding::DecodeBlock(DecodeRequest.Params, DecodeRequest.EncodedBlock, DecodeRequest.DecodedBlock);
	FIoBlockDecoded OnDecoded = MoveTemp(DecodeRequest.OnDecoded);
	check(OnDecoded.IsSet());
	OnDecoded(MoveTemp(DecodeResult));
}

void FIoDispatcherChunkBlockDecoder::LaunchWorker()
{
	RunningTaskCount.fetch_add(1, std::memory_order_relaxed);
	UE::Tasks::Launch(
		TEXT("IoChunkDecodeBlockTask"),
		[this]
		{
			RunWorker();
			RunningTaskCount.fetch_sub(1, std::memory_order_release);
		},
		TaskPriority);
}

void FIoDispatcherChunkBlockDecoder::RunWorker()
{
	for (int32 ConsecutiveJobCount = 0; ConsecutiveJobCount < MaxConsecutiveDecodeJobs; ++ConsecutiveJobCount)
	{
		FIoChunkBlockDecodeRequest DecodeRequest;
		{
			UE::TUniqueLock Lock(Mutex);
			if (TryDequeueDecodeRequest(DecodeRequest) == false)
			{
				ReleaseWorker();
				return;
			}
		}
		ProcessDecodeRequest(MoveTemp(DecodeRequest));
	}

	// Re-launch to yield the worker thread while keeping the worker slot, unless there is nothing left to do or we are shutting down
	{
		UE::TUniqueLock Lock(Mutex);
		if (QueueEntries.IsEmpty() || bShuttingDown)
		{
			ReleaseWorker();
			return;
		}
	}

	LaunchWorker();
}

void FIoDispatcherChunkBlockDecoder::ReleaseWorker()
{
	check(ActiveWorkerCount > 0);
	--ActiveWorkerCount;
	TRACE_COUNTER_INCREMENT(AvailableChunkDecoderWorkerCount);
}

} // namespace UE
