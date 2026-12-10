// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatformIoDispatcher.h"
#include "IoDispatcherFileBackend.h"
#include "Async/AsyncFileHandle.h"
#include "HAL/Event.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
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

#if !UE_BUILD_SHIPPING
// Consoles and mobile take far longer to pull cooked content off storage than a PC SSD does, which is where
// most content-timing bugs surface. These emulate that on any platform by stalling the I/O thread. This impl
// is the one that serves cooked reads on platforms with no I/O dispatcher module of their own (Windows among
// them), so it is where a stall is actually observable. Stalling here rather than through an IPlatformFile
// wrapper because OpenContainer only goes through the FPlatformFileManager chain when
// UE::IsUsingZenPakFileStreaming() is true; otherwise it opens via IPlatformFile::GetPlatformPhysical(), which
// a wrapper would never see. Applying it at this level covers both paths.
float GIoDispatcherSimulatedReadLatencyMS = 0.0f;
static FAutoConsoleVariableRef CVar_IoDispatcherSimulatedReadLatencyMS(
	TEXT("s.IoDispatcherSimulatedReadLatencyMS"),
	GIoDispatcherSimulatedReadLatencyMS,
	TEXT("Test only. Stalls the I/O thread for this long before each cooked block read, to emulate the seek latency of slower storage. Rounded up to the OS sleep granularity, so small values overshoot. 0 disables.")
);

float GIoDispatcherSimulatedReadThroughputMBPerSec = 0.0f;
static FAutoConsoleVariableRef CVar_IoDispatcherSimulatedReadThroughputMBPerSec(
	TEXT("s.IoDispatcherSimulatedReadThroughputMBPerSec"),
	GIoDispatcherSimulatedReadThroughputMBPerSec,
	TEXT("Test only. Caps emulated read bandwidth by stalling the I/O thread in proportion to each block's size. 0 disables.")
);
#endif // !UE_BUILD_SHIPPING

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
	return true;
}

void FGenericFileIoStoreImpl::CloseContainer(uint64 ContainerFileHandle)
{
	check(ContainerFileHandle);
	IFileHandle* FileHandle = reinterpret_cast<IFileHandle*>(ContainerFileHandle);
	delete FileHandle;
}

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

	uint8* Dest;
	check(!NextRequest->ImmediateScatter.Request);
	
	NextRequest->Buffer = AcquiredBuffer;
	AcquiredBuffer = nullptr;
	Dest = NextRequest->Buffer->Memory;

	if (!BlockCache->Read(NextRequest))
	{
		IFileHandle* FileHandle = reinterpret_cast<IFileHandle*>(static_cast<UPTRINT>(NextRequest->ContainerFilePartition->FileHandle));

#if !UE_BUILD_SHIPPING
		// Emulate slower storage. Stalling before OnFilesystemReadStarted keeps the delay outside the stats
		// window, so reported read times stay honest about what the disk actually did.
		if (GIoDispatcherSimulatedReadLatencyMS > 0.0f || GIoDispatcherSimulatedReadThroughputMBPerSec > 0.0f)
		{
			float StallSeconds = GIoDispatcherSimulatedReadLatencyMS / 1000.0f;
			if (GIoDispatcherSimulatedReadThroughputMBPerSec > 0.0f)
			{
				const float BlockSizeMB = float(NextRequest->Size) / (1024.0f * 1024.0f);
				StallSeconds += BlockSizeMB / GIoDispatcherSimulatedReadThroughputMBPerSec;
			}

			if (StallSeconds > 0.0f)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(SimulatedReadLatency);
				FPlatformProcess::Sleep(StallSeconds);
			}
		}
#endif // !UE_BUILD_SHIPPING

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
