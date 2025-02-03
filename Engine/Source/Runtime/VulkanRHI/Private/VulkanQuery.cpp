// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	VulkanQuery.cpp: Vulkan query RHI implementation.
=============================================================================*/

#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanResources.h"
#include "VulkanContext.h"
#include "VulkanCommandBuffer.h"
#include "EngineGlobals.h"
#include "RenderCore.h"

#if VULKAN_QUERY_CALLSTACK
#include "HAL/PlatformStackwalk.h"
#endif

static uint32 GTimestampQueryStage = 0;
TAutoConsoleVariable<int32> GTimestampQueryStageCVar(
	TEXT("r.Vulkan.TimestampQueryStage"),
	GTimestampQueryStage,
	TEXT("Defines which pipeline stage is used for timestamp queries.\n")
	TEXT(" 0: Use VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, less precise measures but less likely to alter performance (default)\n")
	TEXT(" 1: Use VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, more precise measures but may alter performance on some platforms"),
	ECVF_RenderThreadSafe
);

constexpr uint32 GMinNumberOfQueriesInPool = 256;

#if PLATFORM_ANDROID
constexpr int32 NUM_FRAMES_TO_WAIT_REUSE_POOL = 5;
// numbers of frame to wait before releasing QueryPool
constexpr uint32 NUM_FRAMES_TO_WAIT_RELEASE_POOL = 10; 
#else
constexpr int32 NUM_FRAMES_TO_WAIT_REUSE_POOL = 10;
constexpr uint32 NUM_FRAMES_TO_WAIT_RELEASE_POOL = MAX_uint32; // never release
#endif

FVulkanQueryPool::FVulkanQueryPool(FVulkanDevice& InDevice, FVulkanContextCommon* InCommonContext, uint32 InMaxQueries, VkQueryType InQueryType, bool bInShouldAddReset)
	: Device(InDevice)
	, QueryPool(VK_NULL_HANDLE)
	, MaxQueries(InMaxQueries)
	, QueryType(InQueryType)
{
	INC_DWORD_STAT(STAT_VulkanNumQueryPools);
	VkQueryPoolCreateInfo PoolCreateInfo;
	ZeroVulkanStruct(PoolCreateInfo, VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
	PoolCreateInfo.queryType = QueryType;
	PoolCreateInfo.queryCount = MaxQueries;

	VERIFYVULKANRESULT(VulkanRHI::vkCreateQueryPool(Device.GetInstanceHandle(), &PoolCreateInfo, VULKAN_CPU_ALLOCATOR, &QueryPool));
	
	// If host query resets are supported, reset all new query pools on creation
	if (Device.GetOptionalExtensions().HasEXTHostQueryReset)
	{
		VulkanRHI::vkResetQueryPoolEXT(Device.GetInstanceHandle(), QueryPool, 0, MaxQueries);
	}
	else if (bInShouldAddReset && InCommonContext)
	{
		InCommonContext->AddQueryPoolForReset(QueryPool, InMaxQueries);
	}

	QueryOutput.AddZeroed(MaxQueries);
}

FVulkanQueryPool::~FVulkanQueryPool()
{
	DEC_DWORD_STAT(STAT_VulkanNumQueryPools);
	VulkanRHI::vkDestroyQueryPool(Device.GetInstanceHandle(), QueryPool, VULKAN_CPU_ALLOCATOR);
	QueryPool = VK_NULL_HANDLE;
}

bool FVulkanOcclusionQueryPool::CanBeReused()
{
	const uint64 NumWords = NumUsedQueries / 64;
	for (int32 Index = 0; Index < NumWords; ++Index)
	{
		if (AcquiredIndices[Index])
		{
			return false;
		}
	}

	const uint64 Remaining = NumUsedQueries % 64;
	const uint64 Mask = ((uint64)1 << (uint64)Remaining) - 1;
	return Mask == 0 || (AcquiredIndices[NumWords] & Mask) == 0;
}

bool FVulkanOcclusionQueryPool::GetResults()
{
	if (State == EState::RT_PostGetResults)
	{
		return true;
	}

	if (State == RHIT_PostEndBatch)
	{
		check(State == EState::RHIT_PostEndBatch);
		const VkQueryResultFlags QueryResultFlags = VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT;
		const VkResult Result = VulkanRHI::vkGetQueryPoolResults(Device.GetInstanceHandle(), QueryPool, 0, NumUsedQueries, NumUsedQueries * sizeof(uint64), QueryOutput.GetData(), sizeof(uint64), QueryResultFlags);
		VERIFYVULKANRESULT(Result);
		State = EState::RT_PostGetResults;
		return true;
	}

	return false;
}

void FVulkanOcclusionQueryPool::Reset(FVulkanCommandBuffer* InCmdBuffer, uint32 InFrameNumber)
{
	//ensure(State == EState::Undefined || State == EState::RT_PostGetResults);
	FMemory::Memzero(AcquiredIndices.GetData(), AcquiredIndices.GetAllocatedSize());

	NumUsedQueries = 0;
	FrameNumber = InFrameNumber;

	if (Device.GetOptionalExtensions().HasEXTHostQueryReset)
	{
		VulkanRHI::vkResetQueryPoolEXT(GetDevice().GetInstanceHandle(), QueryPool, 0, MaxQueries);
	}
	else
	{
		VulkanRHI::vkCmdResetQueryPool(InCmdBuffer->GetHandle(), QueryPool, 0, MaxQueries);

		// workaround for apparent cache-flush bug in AMD driver implementation of vkCmdResetQueryPool
		if (Device.GetVendorId() == EGpuVendorId::Amd)
		{
			VkMemoryBarrier Barrier;
			ZeroVulkanStruct(Barrier, VK_STRUCTURE_TYPE_MEMORY_BARRIER);
			Barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
			Barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
			VulkanRHI::vkCmdPipelineBarrier(InCmdBuffer->GetHandle(), VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &Barrier, 0, 0, 0, 0);
		}
	}
	
	State = EState::RHIT_PostBeginBatch;
}

void FVulkanCommandListContext::BeginOcclusionQueryBatch(FVulkanCommandBuffer* CmdBuffer, uint32 NumQueriesInBatch)
{
	checkf(!CurrentOcclusionQueryPool, TEXT("BeginOcclusionQueryBatch called without corresponding EndOcclusionQueryBatch!"));
	CurrentOcclusionQueryPool = Device.AcquireOcclusionQueryPool(this, NumQueriesInBatch);
	ensure(CmdBuffer->IsOutsideRenderPass());
	CurrentOcclusionQueryPool->Reset(CmdBuffer, GFrameNumberRenderThread);
}


inline bool FVulkanOcclusionQueryPool::IsStalePool() const
{
	return FrameNumber + NUM_FRAMES_TO_WAIT_REUSE_POOL < GFrameNumberRenderThread;
}

void FVulkanOcclusionQueryPool::FlushAllocatedQueries()
{
	for (int32 Index = 0; Index < AcquiredIndices.Num(); ++Index)
	{
		uint32 QueryIndex = 0;
		uint64 Acquired = AcquiredIndices[Index];
		while (Acquired)
		{
			if (Acquired & 1)
			{
				FVulkanOcclusionQuery* Query =AllocatedQueries[QueryIndex + (Index * 64)];
				Query->State = Query->State == FVulkanOcclusionQuery::EState::RT_GotResults ? FVulkanOcclusionQuery::EState::FlushedFromPoolHadResults : FVulkanOcclusionQuery::EState::Undefined;
				Query->Pool = nullptr;
				Query->IndexInPool = UINT32_MAX;

				AllocatedQueries[QueryIndex + (Index * 64)] = nullptr;
			}
			Acquired = Acquired >> (uint64)1;
			QueryIndex++;
		}

		AcquiredIndices[Index] = Acquired;
	}
}

FVulkanOcclusionQueryPool* FVulkanDevice::AcquireOcclusionQueryPool(FVulkanContextCommon* InCommonContext, uint32 NumQueries)
{
	// At least add one query
	NumQueries = FMath::Max(1u, NumQueries);
	NumQueries = AlignArbitrary(NumQueries, GMinNumberOfQueriesInPool);

	FScopeLock Lock(&OcclusionQueryPoolLock);

	bool bChanged = false;
	for (int32 Index = UsedOcclusionQueryPools.Num() - 1; Index >= 0; --Index)
	{
		FVulkanOcclusionQueryPool* Pool = UsedOcclusionQueryPools[Index];
		if (Pool->CanBeReused())
		{
			UsedOcclusionQueryPools.RemoveAtSwap(Index);
			FreeOcclusionQueryPools.Add(Pool);
			Pool->FreedFrameNumber = GFrameNumberRenderThread;
			bChanged = true;
		}
		else if (Pool->IsStalePool())
		{
			Pool->FlushAllocatedQueries();
			UsedOcclusionQueryPools.RemoveAtSwap(Index);
			FreeOcclusionQueryPools.Add(Pool);
			Pool->FreedFrameNumber = GFrameNumberRenderThread;
			bChanged = true;
		}
	}

	if (FreeOcclusionQueryPools.Num() > 0)
	{
		if (bChanged)
		{
			FreeOcclusionQueryPools.Sort([](FVulkanOcclusionQueryPool& A, FVulkanOcclusionQueryPool& B)
			{
				return A.GetMaxQueries() < B.GetMaxQueries();
			});
		}

		for (int32 Index = 0; Index < FreeOcclusionQueryPools.Num(); ++Index)
		{
			if (NumQueries <= FreeOcclusionQueryPools[Index]->GetMaxQueries())
			{
				FVulkanOcclusionQueryPool* Pool = FreeOcclusionQueryPools[Index];
				FreeOcclusionQueryPools.RemoveAt(Index);
				UsedOcclusionQueryPools.Add(Pool);
				return Pool;
			}
		}
	}

	FVulkanOcclusionQueryPool* Pool = new FVulkanOcclusionQueryPool(*this, InCommonContext, NumQueries);
	UsedOcclusionQueryPools.Add(Pool);
	return Pool;
}

void FVulkanDevice::ReleaseUnusedOcclusionQueryPools()
{
	if (GFrameNumberRenderThread < NUM_FRAMES_TO_WAIT_RELEASE_POOL)
	{
		return;
	}
	
	const uint32 ReleaseFrame = (GFrameNumberRenderThread - NUM_FRAMES_TO_WAIT_RELEASE_POOL);

	FScopeLock Lock(&OcclusionQueryPoolLock);
	for (int32 Index = FreeOcclusionQueryPools.Num() - 1; Index >= 0; --Index)
	{
		FVulkanOcclusionQueryPool* Pool = FreeOcclusionQueryPools[Index];
		if (ReleaseFrame > Pool->FreedFrameNumber) //-V547
		{
			delete Pool;
			FreeOcclusionQueryPools.RemoveAt(Index);
		}
	}
}

void FVulkanCommandListContext::EndOcclusionQueryBatch()
{
	checkf(CurrentOcclusionQueryPool, TEXT("EndOcclusionQueryBatch called without corresponding BeginOcclusionQueryBatch!"));
	CurrentOcclusionQueryPool->EndBatch();
	CurrentOcclusionQueryPool = nullptr;
}


FVulkanOcclusionQuery::FVulkanOcclusionQuery()
	: FVulkanRenderQuery(RQT_Occlusion)
{
	INC_DWORD_STAT(STAT_VulkanNumQueries);
}

FVulkanOcclusionQuery::~FVulkanOcclusionQuery()
{
	if (State != EState::Undefined)
	{
		if (IndexInPool != UINT32_MAX)
		{
			ReleaseFromPool();
		}
		else
		{
			ensure(State == EState::RT_GotResults);
		}
	}

	DEC_DWORD_STAT(STAT_VulkanNumQueries);
}

void FVulkanOcclusionQuery::ReleaseFromPool()
{
	Pool->ReleaseIndex(IndexInPool);
	State = EState::Undefined;
	IndexInPool = UINT32_MAX;
}

#if (RHI_NEW_GPU_PROFILER == 0)
void FVulkanCommandListContext::ReadAndCalculateGPUFrameTime()
{
	check(IsImmediate());

	if (GSupportsTimestampRenderQueries && FrameTiming)
	{
		const uint64 Delta = FrameTiming->GetTiming(false);
		if (Delta > 0)
		{
			const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle();
			const double Frequency = double(FVulkanGPUTiming::GetTimingFrequency());
			GGPUFrameTime = FMath::TruncToInt(double(Delta) / Frequency / SecondsPerCycle);
		}
	}
	else if(!FVulkanPlatform::HasCustomFrameTiming())
	{
		GGPUFrameTime = 0;
	}
}
#endif // (RHI_NEW_GPU_PROFILER == 0)


FRenderQueryRHIRef FVulkanDynamicRHI::RHICreateRenderQuery(ERenderQueryType QueryType)
{
	if (QueryType == RQT_Occlusion)
	{
		FVulkanRenderQuery* Query = new FVulkanOcclusionQuery();
		return Query;
	}
	else if (QueryType == RQT_AbsoluteTime)
	{
		FVulkanTimingQuery* Query = new FVulkanTimingQuery();
		return Query;
	}
	else
	{
		// Dummy!
		ensureMsgf(0, TEXT("Unknown QueryType %d"), QueryType);
	}
	FVulkanRenderQuery* Query = new FVulkanRenderQuery(QueryType);
	return Query;
}

bool FVulkanDynamicRHI::RHIGetRenderQueryResult(FRHIRenderQuery* QueryRHI, uint64& OutNumPixels, bool bWait, uint32 GPUIndex)
{
	FVulkanRenderQuery* BaseQuery = ResourceCast(QueryRHI);

	if (!ensureMsgf(BaseQuery->SyncPoint, TEXT("Attempt to get result data for an FRHIRenderQuery that was never used in a command list.")))
	{
		OutNumPixels = 0;
		return false;
	}

	if (!BaseQuery->SyncPoint->IsComplete())
	{
		if (bWait)
		{
			FRenderThreadIdleScope IdleScope(ERenderThreadIdleTypes::WaitingForGPUQuery);
			ProcessInterruptQueueUntil(BaseQuery->SyncPoint);
		}
		else
		{
			return false;
		}
	}

	if (BaseQuery->QueryType == RQT_Occlusion)
	{
		FVulkanOcclusionQuery* Query = static_cast<FVulkanOcclusionQuery*>(BaseQuery);
		if (Query->State == FVulkanOcclusionQuery::EState::RT_GotResults || Query->State == FVulkanOcclusionQuery::EState::FlushedFromPoolHadResults)
		{
			OutNumPixels = Query->Result;
			return true;
		}

		if (Query->State == FVulkanOcclusionQuery::EState::Undefined)
		{
			UE_LOG(LogVulkanRHI, Verbose, TEXT("Stale query asking for result!"));
			return false;
		}

		ensure(Query->State == FVulkanOcclusionQuery::EState::RHI_PostEnd);
		if (Query->Pool->GetResults())
		{
			Query->Result = Query->Pool->GetResultValue(Query->IndexInPool);
			Query->ReleaseFromPool();
			Query->State = FVulkanOcclusionQuery::EState::RT_GotResults;
			OutNumPixels = Query->Result;
			return true;
		}
	}
	else if (BaseQuery->QueryType == RQT_AbsoluteTime)
	{
		auto ToMicroseconds = [](uint64 Timestamp) -> uint64
		{
#if RHI_NEW_GPU_PROFILER
			checkNoEntry(); // @todo - new gpu profiler
			return 0;
#else
			const double Frequency = double(FVulkanGPUTiming::GetTimingFrequency());
			uint64 Microseconds = (uint64)((double(Timestamp) / Frequency) * 1000.0 * 1000.0);
			return Microseconds;
#endif
		};

		FVulkanTimingQuery* Query = static_cast<FVulkanTimingQuery*>(BaseQuery);
		if ((Query->Pool == nullptr) && bWait)
		{
			// Blocking was requested, so, we need to wait for the RHI thread to catch up.
			FRHICommandListImmediate::Get().ImmediateFlush(EImmediateFlushType::FlushRHIThread);
			check(Query->Pool != nullptr);
		}

		check(Query->Pool && (Query->Pool->CurrentTimestamp < Query->Pool->BufferSize));
		int32 TimestampIndex = Query->Pool->CurrentTimestamp;
		if (!bWait)
		{
			// Quickly check the most recent measurements to see if any of them has been resolved.  Do not flush these queries.
			for (uint32 IssueIndex = 1; IssueIndex < Query->Pool->NumIssuedTimestamps; ++IssueIndex)
			{
				const FVulkanTimingQueryPool::FCmdBufferFence& StartQuerySyncPoint = Query->Pool->TimestampListHandles[TimestampIndex];
				if (StartQuerySyncPoint.SyncPoint->IsComplete())
				{
					Query->Pool->ResultsBuffer->InvalidateMappedMemory();
					const uint64* Data = Query->Pool->MappedPointer;
					OutNumPixels = ToMicroseconds(Data[TimestampIndex]);
					return true;
				}

				TimestampIndex = (TimestampIndex + Query->Pool->BufferSize - 1) % Query->Pool->BufferSize;
			}
		}

		if (Query->Pool->NumIssuedTimestamps > 0 || bWait)
		{
			// None of the (NumIssuedTimestamps - 1) measurements were ready yet,
			// so check the oldest measurement more thoroughly.
			// This really only happens if occlusion and frame sync event queries are disabled, otherwise those will block until the GPU catches up to 1 frame behind

			const bool bBlocking = (Query->Pool->NumIssuedTimestamps == Query->Pool->BufferSize) || bWait;
			{
				FRenderThreadIdleScope IdleScope(ERenderThreadIdleTypes::WaitingForGPUQuery);
				SCOPE_CYCLE_COUNTER(STAT_RenderQueryResultTime);

				if (bBlocking)
				{
					const FVulkanTimingQueryPool::FCmdBufferFence& StartQuerySyncPoint = Query->Pool->TimestampListHandles[TimestampIndex];

					// CPU wait for query results to be ready.
					if (!StartQuerySyncPoint.SyncPoint->IsComplete())
					{
						FVulkanDynamicRHI::Get().ProcessInterruptQueueUntil(StartQuerySyncPoint.SyncPoint);
					}
				}

				Query->Pool->ResultsBuffer->InvalidateMappedMemory();
			}

			const uint64* Data = Query->Pool->MappedPointer;
			OutNumPixels = ToMicroseconds(Data[TimestampIndex]);
			return true;
		}
	}

	return false;
}

void FVulkanDynamicRHI::RHIEndRenderQuery_TopOfPipe(FRHICommandListBase& RHICmdList, FRHIRenderQuery* RenderQuery)
{
	const uint32 GPUIndex = 0;

	FVulkanRenderQuery* Query = ResourceCast(RenderQuery);
	auto& QueryBatchData = RHICmdList.GetQueryBatchData(Query->QueryType);

	if (QueryBatchData[GPUIndex])
	{
		// This query belongs to a batch. Use the sync point we created earlier
		Query->SyncPoint = static_cast<FVulkanSyncPoint*>(QueryBatchData[GPUIndex]);
	}
	else
	{
		// Queries issued outside of a batch use one sync point per query.
//		check(Query->SyncPoint == nullptr);
		Query->SyncPoint = CreateVulkanSyncPoint();

		RHICmdList.EnqueueLambda([SyncPoint = Query->SyncPoint](FRHICommandListBase& ExecutingCmdList)
		{
			FVulkanCommandListContext& Context = FVulkanCommandListContext::Get(ExecutingCmdList);
			Context.AddPendingSyncPoint(SyncPoint);
		});
	}

	// Enqueue the RHI command to record the EndQuery() call on the context.
	FDynamicRHI::RHIEndRenderQuery_TopOfPipe(RHICmdList, RenderQuery);
}

void FVulkanDynamicRHI::RHIBeginRenderQueryBatch_TopOfPipe(FRHICommandListBase& RHICmdList, ERenderQueryType QueryType)
{
	// Each query batch uses a single sync point to signal when the results are ready.
	const uint32 GPUIndex = 0;

	auto& QueryBatchData = RHICmdList.GetQueryBatchData(QueryType);
	checkf(QueryBatchData[GPUIndex] == nullptr, TEXT("A query batch for this type has already begun on this command list."));

	FVulkanSyncPointRef SyncPoint = CreateVulkanSyncPoint();

	// Keep a reference in the RHI command list, so we can retrieve it later in BeginQuery/EndQuery/EndBatch.
	QueryBatchData[GPUIndex] = SyncPoint.GetReference();
	SyncPoint->AddRef();
}

void FVulkanDynamicRHI::RHIEndRenderQueryBatch_TopOfPipe(FRHICommandListBase& RHICmdList, ERenderQueryType QueryType)
{
	const uint32 GPUIndex = 0;

	auto& QueryBatchData = RHICmdList.GetQueryBatchData(QueryType);
	checkf(QueryBatchData[GPUIndex], TEXT("A query batch for this type is not open on this command list."));

	FVulkanSyncPointRef SyncPoint = static_cast<FVulkanSyncPoint*>(QueryBatchData[GPUIndex]);

	// Clear the sync point reference on the RHI command list
	SyncPoint->Release();
	QueryBatchData[GPUIndex] = nullptr;

	RHICmdList.EnqueueLambda([SyncPoint = MoveTemp(SyncPoint), QueryType](FRHICommandListBase& ExecutingCmdList)
	{
		FVulkanCommandListContext& Context = FVulkanCommandListContext::Get(ExecutingCmdList);
		Context.AddPendingSyncPoint(SyncPoint);
	});
}

void FVulkanCommandListContext::RHIBeginRenderQuery(FRHIRenderQuery* QueryRHI)
{
	FVulkanRenderQuery* BaseQuery = ResourceCast(QueryRHI);
	if (BaseQuery->QueryType == RQT_Occlusion)
	{
		check(CurrentOcclusionQueryPool);
		FVulkanOcclusionQuery* Query = static_cast<FVulkanOcclusionQuery*>(BaseQuery);
		if (Query->State == FVulkanOcclusionQuery::EState::RHI_PostEnd)
		{
			Query->ReleaseFromPool();
		}
		else if (Query->State == FVulkanOcclusionQuery::EState::RT_GotResults)
		{
			// Nothing to do here...
		}
		else
		{
			ensure(Query->State == FVulkanOcclusionQuery::EState::Undefined || Query->State == FVulkanOcclusionQuery::EState::FlushedFromPoolHadResults);
		}
		Query->State = FVulkanOcclusionQuery::EState::RHI_PostBegin;
		const uint32 IndexInPool = CurrentOcclusionQueryPool->AcquireIndex(Query);
		Query->Pool = CurrentOcclusionQueryPool;
		Query->IndexInPool = IndexInPool;
		FVulkanCommandBuffer& CommandBuffer = GetCommandBuffer();
		VulkanRHI::vkCmdBeginQuery(CommandBuffer.GetHandle(), CurrentOcclusionQueryPool->GetHandle(), IndexInPool, VK_QUERY_CONTROL_PRECISE_BIT);
	}
	else if (BaseQuery->QueryType == RQT_AbsoluteTime)
	{
		ensureMsgf(0, TEXT("Timing queries should NOT call RHIBeginRenderQuery()!"));
	}
}

void FVulkanCommandListContext::RHIEndRenderQuery(FRHIRenderQuery* QueryRHI)
{
	FVulkanRenderQuery* BaseQuery = ResourceCast(QueryRHI);
	if (BaseQuery->QueryType == RQT_Occlusion)
	{
		check(CurrentOcclusionQueryPool);
		FVulkanOcclusionQuery* Query = static_cast<FVulkanOcclusionQuery*>(BaseQuery);
		ensure(Query->State == FVulkanOcclusionQuery::EState::RHI_PostBegin);
		Query->State = FVulkanOcclusionQuery::EState::RHI_PostEnd;
		VulkanRHI::vkCmdEndQuery(GetCommandBuffer().GetHandle(), CurrentOcclusionQueryPool->GetHandle(), Query->IndexInPool);
	}
	else if (BaseQuery->QueryType == RQT_AbsoluteTime)
	{
		FVulkanTimingQuery* Query = static_cast<FVulkanTimingQuery*>(BaseQuery);

		if (Query->Pool == nullptr)
		{
			Query->Pool = new FVulkanTimingQueryPool(Device, this, 4);
			Query->Pool->ResultsBuffer = Device.GetStagingManager().AcquireBuffer(Query->Pool->BufferSize * sizeof(uint64), VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
			Query->Pool->MappedPointer = (uint64*)Query->Pool->ResultsBuffer->GetMappedPointer();
		}

		Query->Pool->CurrentTimestamp = (Query->Pool->CurrentTimestamp + 1) % Query->Pool->BufferSize;
		const uint32 QueryEndIndex = Query->Pool->CurrentTimestamp;
		const VkPipelineStageFlagBits QueryPipelineStage = GTimestampQueryStage ? VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
		FVulkanCommandBuffer& CommandBuffer = GetCommandBuffer();
		VulkanRHI::vkCmdWriteTimestamp(CommandBuffer.GetHandle(), QueryPipelineStage, Query->Pool->GetHandle(), QueryEndIndex);
		CommandBuffer.AddPendingTimestampQuery(QueryEndIndex, 1, Query->Pool->GetHandle(), Query->Pool->ResultsBuffer->GetHandle(), true);
		Query->Pool->TimestampListHandles[QueryEndIndex].SyncPoint = GetContextSyncPoint();
		Query->Pool->TimestampListHandles[QueryEndIndex].FrameCount = GetFrameCounter();
		Query->Pool->NumIssuedTimestamps = FMath::Min<uint32>(Query->Pool->NumIssuedTimestamps + 1, Query->Pool->BufferSize);
	}
}

#if (RHI_NEW_GPU_PROFILER == 0)
void FVulkanCommandListContext::RHICalibrateTimers(FRHITimestampCalibrationQuery* CalibrationQuery)
{
	if (Device.GetOptionalExtensions().HasEXTCalibratedTimestamps)
	{
		FGPUTimingCalibrationTimestamp CalibrationTimestamp = Device.GetCalibrationTimestamp();
		CalibrationQuery->CPUMicroseconds[0] = CalibrationTimestamp.CPUMicroseconds;
		CalibrationQuery->GPUMicroseconds[0] = CalibrationTimestamp.GPUMicroseconds;
	}
}
#endif

void FVulkanCommandListContext::WriteBeginTimestamp(FVulkanCommandBuffer* CmdBuffer)
{
#if (RHI_NEW_GPU_PROFILER == 0)
	FrameTiming->StartTiming(CmdBuffer);
#endif
}

void FVulkanCommandListContext::WriteEndTimestamp(FVulkanCommandBuffer* CmdBuffer)
{
#if (RHI_NEW_GPU_PROFILER == 0)
	FrameTiming->EndTiming(CmdBuffer);
#endif
}

FVulkanTimingQuery::FVulkanTimingQuery()
	: FVulkanRenderQuery(RQT_AbsoluteTime)
{
}

FVulkanTimingQuery::~FVulkanTimingQuery()
{
	if (Pool != nullptr)
	{
		Pool->GetDevice().GetStagingManager().ReleaseBuffer(nullptr, Pool->ResultsBuffer);
		delete Pool;
	}
}
