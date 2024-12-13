// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanContext.h"
#include "VulkanCommandBuffer.h"
#include "VulkanMemory.h"
#include "VulkanResources.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanPendingState.h"
#include "DynamicRHI.h"

int32 GVulkanTempBlockSize = 4 * 1024 * 1024;
static FAutoConsoleVariableRef GCVarVulkanTempBlockSize(
	TEXT("r.Vulkan.TempBlockSize"),
	GVulkanTempBlockSize,
	TEXT("Size of the temporary blocks allocate by contexts, used for single use ub allocs and copies (default: 4MB)."),
	ECVF_ReadOnly
);



FVulkanContextCommon::FVulkanContextCommon(FVulkanDevice& InDevice, FVulkanQueue& InQueue)
	: Device(InDevice)
	, Queue(InQueue)
	, Pool(InDevice, *this)
{
	Pool.Create(Queue.GetFamilyIndex());
}

FVulkanContextCommon::~FVulkanContextCommon()
{
}

void FVulkanContextCommon::NewPayload()
{
	EndPayload();
	Payloads.Add(new FVulkanPayload(Queue));
	CurrentPhase = EPhase::Wait;
}

void FVulkanContextCommon::EndPayload()
{
	if ((Payloads.Num() > 0) && (Payloads.Last()->CommandBuffers.Num() > 0))
	{
		FVulkanCommandBuffer* CommandBuffer = Payloads.Last()->CommandBuffers.Last();
		checkSlow(!CommandBuffer->IsSubmitted() && CommandBuffer->HasBegun());

		if (!CommandBuffer->IsOutsideRenderPass())
		{
			UE_LOG(LogVulkanRHI, Warning, TEXT("Forcing EndRenderPass() for submission"));
			CommandBuffer->EndRenderPass();
		}

		CommandBuffer->End();
	}
}

// Complete recording of the current command list set, and appends the resulting
// payloads to the given array. Resets the context so new commands can be recorded.
void FVulkanContextCommon::Finalize(TArray<FVulkanPayload*>& OutPayloads)
{
	EndPayload();

	if (FVulkanPayload* ResetPayload = FlushResetQueryPools())
	{
		OutPayloads.Add(ResetPayload);
	}

	OutPayloads.Append(MoveTemp(Payloads));

	if (ContextSyncPoint.IsValid())
	{
		// If the last payload has no space for the ContextSyncPoint, then add a dummy payload
		if ((OutPayloads.Num() == 0) || OutPayloads.Last()->SyncPoint.IsValid())
		{
			OutPayloads.Add(new FVulkanPayload(Queue));
		}
		OutPayloads.Last()->SyncPoint = ContextSyncPoint;
		ContextSyncPoint = nullptr;
	}
}

void FVulkanContextCommon::AddQueryPoolForReset(VkQueryPool QueryPool, uint32 Size)
{
	FScopeLock ScopeLock(&Pool.CS);
	FQueryPoolReset QPR = { QueryPool, Size };
	PoolResets.Add(QPR);
}

FVulkanPayload* FVulkanContextCommon::FlushResetQueryPools()
{
	FScopeLock ScopeLock(&Pool.CS);
	if (PoolResets.Num())
	{
		FVulkanCommandBuffer* PoolResetCommandBuffer = PrepareNewCommandBuffer(false);
		const VkCommandBuffer CommandBufferHandle = PoolResetCommandBuffer->GetHandle();
		for (FQueryPoolReset& QPR : PoolResets)
		{
			VulkanRHI::vkCmdResetQueryPool(CommandBufferHandle, QPR.Pool, 0, QPR.Size);
		}
		PoolResetCommandBuffer->End();

		FVulkanPayload* ResetPayload = new FVulkanPayload(Queue);
		ResetPayload->CommandBuffers.Add(PoolResetCommandBuffer);
		PoolResets.Empty();
		return ResetPayload;
	}
	return nullptr;
}

// :todo-jn: deprecated, on its way to being removed.  Should not be called, bypasses potential UploadContext which could mess up ordering.
void FVulkanContextCommon::SubmitActiveCmdBuffer(FVulkanDynamicRHI* DynamicRHI)
{
	FVulkanPlatformCommandList* FinalizedPayloads = new FVulkanPlatformCommandList;
	Finalize(*FinalizedPayloads);

	FDynamicRHI::FRHISubmitCommandListsArgs Args;
	Args.CommandLists.Add(FinalizedPayloads);
	DynamicRHI->RHISubmitCommandLists(MoveTemp(Args));
}

#if VULKAN_DELETE_STALE_CMDBUFFERS
struct FRHICommandFreeUnusedCmdBuffers final : public FRHICommand<FRHICommandFreeUnusedCmdBuffers>
{
	FVulkanCommandBufferPool* Pool;
	FVulkanQueue* Queue;
	bool bTrimMemory;

	FRHICommandFreeUnusedCmdBuffers(FVulkanCommandBufferPool* InPool, FVulkanQueue* InQueue, bool bInTrimMemory)
		: Pool(InPool)
		, Queue(InQueue)
		, bTrimMemory(bInTrimMemory)
	{
	}

	void Execute(FRHICommandListBase& CmdList)
	{
		Pool->FreeUnusedCmdBuffers(Queue, bTrimMemory);
	}
};
#endif

void FVulkanContextCommon::FreeUnusedCmdBuffers(bool bTrimMemory)
{
#if VULKAN_DELETE_STALE_CMDBUFFERS
	FRHICommandList& RHICmdList = FRHICommandListExecutor::GetImmediateCommandList();
	if (!IsInRenderingThread() || (RHICmdList.Bypass() || !IsRunningRHIInSeparateThread()))
	{
		Pool.FreeUnusedCmdBuffers(&Queue, bTrimMemory);
	}
	else
	{
		check(IsInRenderingThread());
		ALLOC_COMMAND_CL(RHICmdList, FRHICommandFreeUnusedCmdBuffers)(&Pool, &Queue, bTrimMemory);
	}
#endif
}

FVulkanCommandBuffer* FVulkanContextCommon::PrepareNewCommandBuffer(bool bTransferLayoutMgr)
{
	FScopeLock ScopeLock(&Pool.CS);

	FVulkanCommandBuffer* NewCommandBuffer = nullptr;

	for (int32 Index = 0; Index < Pool.CmdBuffers.Num(); ++Index)
	{
		FVulkanCommandBuffer* CmdBuffer = Pool.CmdBuffers[Index];
		if (CmdBuffer->State == FVulkanCommandBuffer::EState::ReadyForBegin || CmdBuffer->State == FVulkanCommandBuffer::EState::NeedReset)
		{
			NewCommandBuffer = CmdBuffer;
			break;
		}
		else
		{
			check(CmdBuffer->IsSubmitted() || CmdBuffer->HasEnded());
		}
	}

	// All cmd buffers are being executed still, create a new one
	if (!NewCommandBuffer)
	{
		NewCommandBuffer = Pool.Create();
	}

	// Move the layout mgr forward to the new commandbuffer
	// NOTE: LayoutMgr should be in context, but it will get removed soon anyhow
	if (bTransferLayoutMgr && Payloads.Num())
	{
		FVulkanCommandBuffer* LastCommandBuffer = nullptr;
		for (int32 PayloadIndex = Payloads.Num() - 1; PayloadIndex >= 0; --PayloadIndex)
		{
			if (Payloads[PayloadIndex]->CommandBuffers.Num())
			{
				LastCommandBuffer = Payloads[PayloadIndex]->CommandBuffers.Last();
				break;
			}
		}

		if (LastCommandBuffer)
		{
			LastCommandBuffer->GetLayoutManager().TransferTo(NewCommandBuffer->GetLayoutManager());
		}
	}

	NewCommandBuffer->Begin();
	return NewCommandBuffer;
}

#if (RHI_NEW_GPU_PROFILER == 0)
uint32 FVulkanContextCommon::CalculateGPUTime()
{
	uint32 Time = 0;
	return Time;
}
#endif // (RHI_NEW_GPU_PROFILER == 0)


FVulkanCommandListContext::FVulkanCommandListContext(FVulkanDynamicRHI* InRHI, FVulkanDevice& InDevice, FVulkanQueue& InQueue, FVulkanCommandListContext* InImmediate)
	: FVulkanContextCommon(InDevice, InQueue)
	, RHI(InRHI)
	, Immediate(InImmediate)
#if (RHI_NEW_GPU_PROFILER == 0)
	, GpuProfiler(this, &InDevice)
#endif
{
#if (RHI_NEW_GPU_PROFILER == 0)
	FrameTiming = new FVulkanGPUTiming(this, &InDevice);
	FrameTiming->Initialize();
#endif

	if (IsImmediate())
	{
		// Insert the Begin frame timestamp query. On EndDrawingViewport() we'll insert the End and immediately after a new Begin()
		WriteBeginTimestamp(GetActiveCmdBuffer());

		// Flush the cmd buffer immediately to ensure a valid
		// 'Last submitted' cmd buffer exists at frame 0.
		SubmitActiveCmdBuffer();
	}

	// Create Pending state, contains pipeline states such as current shader and etc..
	PendingGfxState = new FVulkanPendingGfxState(&Device, *this);
	PendingComputeState = new FVulkanPendingComputeState(&Device, *this);

	// Currently used for UB and copies
	{
		uint32 BlockAlignment = FMath::Max<uint32>(Device.GetLimits().minUniformBufferOffsetAlignment, 16u);
		VkBufferUsageFlags BufferUsageFlags =
			(Device.GetOptionalExtensions().HasBufferDeviceAddress ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0) |
			VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
			VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
		if (Device.GetOptionalExtensions().HasRayTracingPipeline)
		{
			BufferUsageFlags |= VK_BUFFER_USAGE_SHADER_BINDING_TABLE_BIT_KHR;
			BlockAlignment = FMath::Max<uint32>(Device.GetOptionalExtensionProperties().RayTracingPipelineProps.shaderGroupBaseAlignment, BlockAlignment);
		}
		TempBlockAllocator = new VulkanRHI::FTempBlockAllocator(&InDevice, GVulkanTempBlockSize, BlockAlignment, BufferUsageFlags);
	}

	GlobalUniformBuffers.AddZeroed(FUniformBufferStaticSlotRegistry::Get().GetSlotCount());
}

void FVulkanCommandListContext::ReleasePendingState()
{
	delete PendingGfxState;
	PendingGfxState = nullptr;

	delete PendingComputeState;
	PendingComputeState = nullptr;
}

FVulkanCommandListContext::~FVulkanCommandListContext()
{
	if (GSupportsTimestampRenderQueries)
	{
#if (RHI_NEW_GPU_PROFILER == 0)
		FrameTiming->Release();
		delete FrameTiming;
		FrameTiming = nullptr;
#endif
	}

	delete TempBlockAllocator;
	delete PendingGfxState;
	delete PendingComputeState;
}



TLockFreePointerListUnordered<FVulkanUploadContext, PLATFORM_CACHE_LINE_SIZE> FVulkanUploadContext::Pool;
void FVulkanUploadContext::DestroyPool()
{
	while (FVulkanUploadContext* Context = FVulkanUploadContext::Pool.Pop())
	{
		delete Context;
	}
}


FVulkanUploadContext::FVulkanUploadContext(FVulkanDevice& InDevice, FVulkanQueue& InQueue)
	: FVulkanContextCommon(InDevice, InQueue)
{

}
FVulkanUploadContext::~FVulkanUploadContext()
{

}

IRHIUploadContext* FVulkanDynamicRHI::RHIGetUploadContext()
{
	FVulkanUploadContext* Context = FVulkanUploadContext::Pool.Pop();
	if (!Context)
	{
		// :todo-jn: locked to graphics queue for now
		Context = new FVulkanUploadContext(*Device, *Device->GetGraphicsQueue());
	}
	return Context;
}