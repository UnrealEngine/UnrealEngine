// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IO/IoDispatcherConfig.h"
#include "Misc/CommandLine.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Parse.h"

#ifndef UE_PLATFORM_IO_DISPATCHER_ENABLED
#define UE_PLATFORM_IO_DISPATCHER_ENABLED !WITH_EDITOR
#endif

int32 GIoDispatcherBufferSizeKB = 256;
static FAutoConsoleVariableRef CVar_IoDispatcherBufferSizeKB(
	TEXT("s.IoDispatcherBufferSizeKB"),
	GIoDispatcherBufferSizeKB,
	TEXT("IoDispatcher read buffer size (in kilobytes).")
);

int32 GIoDispatcherBufferAlignment = 4096;
static FAutoConsoleVariableRef CVar_IoDispatcherBufferAlignment(
	TEXT("s.IoDispatcherBufferAlignment"),
	GIoDispatcherBufferAlignment,
	TEXT("IoDispatcher read buffer alignment.")
);

int32 GIoDispatcherBufferMemoryMB = 8;
static FAutoConsoleVariableRef CVar_IoDispatcherBufferMemoryMB(
	TEXT("s.IoDispatcherBufferMemoryMB"),
	GIoDispatcherBufferMemoryMB,
	TEXT("IoDispatcher buffer memory size (in megabytes).")
);

int32 GIoDispatcherDecompressionWorkerCount = 4;
static FAutoConsoleVariableRef CVar_IoDispatcherDecompressionWorkerCount(
	TEXT("s.IoDispatcherDecompressionWorkerCount"),
	GIoDispatcherDecompressionWorkerCount,
	TEXT("IoDispatcher decompression worker count.")
);

int32 GIoDispatcherCacheSizeMB = 0;
static FAutoConsoleVariableRef CVar_IoDispatcherCacheSizeMB(
	TEXT("s.IoDispatcherCacheSizeMB"),
	GIoDispatcherCacheSizeMB,
	TEXT("IoDispatcher cache memory size (in megabytes).")
);

int32 GIoDispatcherCacheFullyUsedBlocks = 0;
static FAutoConsoleVariableRef CVar_IoDispatcherCacheFullyUsedBlocks(
	TEXT("s.IoDispatcherCacheFullyUsedBlocks"),
	GIoDispatcherCacheFullyUsedBlocks,
	TEXT("If > 0, the file block cache also retains blocks whose bytes were entirely consumed by the requests that read them. ")
	TEXT("By default only partially consumed blocks are retained, so the cache only serves compressed blocks straddling a file block boundary. ")
	TEXT("Enabling this makes it a general reuse cache, which needs a far larger s.IoDispatcherCacheSizeMB to pay off.")
);

int32 GIoDispatcherSortRequestsByOffset = 1;
static FAutoConsoleVariableRef CVar_IoDispatcherSortRequestsByOffset(
	TEXT("s.IoDispatcherSortRequestsByOffset"),
	GIoDispatcherSortRequestsByOffset,
	TEXT("If > 0, io dispatcher sorts the outstanding request queue by offset rather than sequence.")
);

int32 GIoDispatcherMaintainSortingOnPriorityChange = 1;
static FAutoConsoleVariableRef CVar_IoDispatcherMaintainSortingOnPriorityChange(
	TEXT("s.IoDispatcherMaintainSortingOnPriorityChange"),
	GIoDispatcherMaintainSortingOnPriorityChange,
	TEXT("If s.IoDispatcherSortRequestsByOffset > 0 and this > 0, io dispatcher remembers the last file handle/offset read from even when switching priority levels.")
);

int32 GIoDispatcherMaxForwardSeekKB = 0;
static FAutoConsoleVariableRef CVar_IoDispatcherMaxForwardSeekKB(
	TEXT("s.IoDispatcherMaxForwardSeekKB"),
	GIoDispatcherMaxForwardSeekKB,
	TEXT("If s.IoDispatcherSortRequestsByOffset is enabled and this is > 0, if the next sequential read is further than this offset from the last one, read the oldest request instead")
);

int32 GIoDispatcherRequestLatencyCircuitBreakerMS = 0;
static FAutoConsoleVariableRef CVar_IoDispatcherRequestLatencyCircuitBreakerMS(
	TEXT("s.IoDispatcherRequestLatencyCircuitBreakerMS"),
	GIoDispatcherRequestLatencyCircuitBreakerMS,
	TEXT("If s.IoDispatcherSortRequestsByOffset is enabled and this is >0, if the oldest request has been in the queue for this long, read it instead of the most optimal read")
);

int32 GIoDispatcherTocsEnablePerfectHashing = 1;
static FAutoConsoleVariableRef CVar_IoDispatcherTocsEnablePerfectHashing(
	TEXT("s.IoDispatcherTocsEnablePerfectHashing"),
	GIoDispatcherTocsEnablePerfectHashing,
	TEXT("Enable perfect hashmap lookups for iostore tocs")
);

int32 GIoDispatcherCanDecompressOnStarvation = 1;
static FAutoConsoleVariableRef CVar_IoDispatcherCanDecompressOnStarvation(
	TEXT("s.IoDispatcherCanDecompressOnStarvation"),
	GIoDispatcherCanDecompressOnStarvation,
	TEXT("IoDispatcher thread will help with decompression tasks when all worker threads are IO starved to avoid deadlocks on low core count")
);

int32 GIoDispatcherForceSynchronousScatter = 0;
static FAutoConsoleVariableRef CVar_IoDispatcherForceSynchronousScatter(
	TEXT("s.IoDispatcherForceSynchronousScatter"),
	GIoDispatcherForceSynchronousScatter,
	TEXT("Force scatter jobs to be synchronous on the IODispatcher thread.\n")
	TEXT("This can avoid deadlocks in cases where background tasks end up waiting on I/O and we don't have enough background task threads to fulfill decompression requests.")
);

int32 GIoDispatcherDecompressOnIdle = 0;
static FAutoConsoleVariableRef CVar_GIoDispatcherDecompressOnIdle(
	TEXT("s.IoDispatcherDecompressOnIdle"),
	GIoDispatcherDecompressOnIdle,
	TEXT("When enabled the I/O dispatcher thread will help out decompress chunk blocks when idle.")
);

int32 GIoDispatcherMaxConsecutiveDecompressionJobs = 4;
static FAutoConsoleVariableRef CVar_IoDispatcherMaxConsecutiveDecompressionJobs(
	TEXT("s.IoDispatcherMaxConsecutiveDecompressionJobs"),
	GIoDispatcherMaxConsecutiveDecompressionJobs,
	TEXT("Max consecutive decompression jobs before re-launching tasks.")
);

int32 GIoDispatcherMaxResolveBatchSize = 512;
static FAutoConsoleVariableRef CVar_IoDispatcherMaxResolveBatchSize(
	TEXT("s.IoDispatcherMaxResolveBatchSize"),
	GIoDispatcherMaxResolveBatchSize,
	TEXT("")
);

float GIoDispatcherDecoderShutdownTimeoutSeconds = 5.0f;
static FAutoConsoleVariableRef CVar_IoDispatcherDecoderShutdownTimeoutSeconds(
	TEXT("s.IoDispatcherDecoderShutdownTimeoutSeconds"),
	GIoDispatcherDecoderShutdownTimeoutSeconds,
	TEXT("Max time in seconds to wait for pending chunk block decode requests to complete at shutdown. Clamped to [1, 10].")
);

float GIoDispatcherChunkBlockPoolMultiplier = 1.5f;
static FAutoConsoleVariableRef CVar_IoDispatcherChunkBlockPoolMultiplier(
	TEXT("s.IoDispatcherChunkBlockPoolMultiplier"),
	GIoDispatcherChunkBlockPoolMultiplier,
	TEXT("Multiplier applied to s.IoDispatcherDecompressionWorkerCount to get the number of chunk block decode buffers (rounded up, at least 1). ")
	TEXT("Values above 1 let more blocks be queued for decoding than there are decompression workers. Read when the platform I/O dispatcher is initialized.")
);

bool GIoDispatcherServiceThreadDecodeOnIdle = true;
static FAutoConsoleVariableRef CVar_IoDispatcherServiceThreadDecodeOnIdle(
	TEXT("s.IoDispatcherServiceThreadDecodeOnIdle"),
	GIoDispatcherServiceThreadDecodeOnIdle,
	TEXT("If true, the platform I/O dispatcher threads decode queued chunk blocks themselves instead of only waiting: ")
	TEXT("the I/O thread while it waits for file block memory, and the support thread when it has nothing else to do and all decode buffers are in use.")
);

uint32 GetIoDispatcherChunkBlockPoolSize()
{
	// The chunk block decoder clamps its worker count to [1, 16], so don't size the pool for workers that will never run
	const float WorkerCount = float(FMath::Clamp(GIoDispatcherDecompressionWorkerCount, 1, 16));
	return uint32(FMath::Max(FMath::CeilToInt32(WorkerCount * GIoDispatcherChunkBlockPoolMultiplier), 1));
}

bool IsPlatformIoDispatcherEnabled()
{
	static struct FIoDispatcherConfig
	{
		bool bPlatformIoDispatcherEnabled = UE_PLATFORM_IO_DISPATCHER_ENABLED;
		FIoDispatcherConfig(const TCHAR* CmdLine)
		{
			FUtf8StringView ConfigRulesValue = FPlatformMisc::GetConfigRulesVariableAsUtf8("PlatformIo");
			if (!ConfigRulesValue.IsEmpty())
			{
				bPlatformIoDispatcherEnabled = ConfigRulesValue.Equals("1");
			}

			if (FParse::Param(CmdLine, TEXT("NoPlatformIo")))
			{
				bPlatformIoDispatcherEnabled = false;
				return;
			}

			bPlatformIoDispatcherEnabled |= FParse::Param(CmdLine, TEXT("PlatformIo"));
			if (!bPlatformIoDispatcherEnabled)
			{
				FString Line;
				const bool bShouldStopOnSeparator = false;
				while (FParse::Value(CmdLine, TEXT("ExecCmds="), Line, bShouldStopOnSeparator, &CmdLine) && !bPlatformIoDispatcherEnabled)
				{
					bPlatformIoDispatcherEnabled = Line.Contains(TEXT("s.PlatformIo 1"), ESearchCase::IgnoreCase);
				}
			}
		}
	} IoDispatcherConfig(FCommandLine::Get());

	return IoDispatcherConfig.bPlatformIoDispatcherEnabled;
}
