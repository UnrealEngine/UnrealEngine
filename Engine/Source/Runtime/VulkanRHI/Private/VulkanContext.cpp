// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanContext.h"
#include "VulkanCommandBuffer.h"
#include "VulkanMemory.h"
#include "VulkanResources.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanPendingState.h"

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

	ActiveCmdBuffer = Pool.Create(false);
	ActiveCmdBuffer->InitializeTimings(this);
	ActiveCmdBuffer->Begin();
}

FVulkanContextCommon::~FVulkanContextCommon()
{
}

void FVulkanContextCommon::WaitForCmdBuffer(FVulkanCommandBuffer* CmdBuffer, float TimeInSecondsToWait)
{
	FScopeLock ScopeLock(&Pool.CS);
	check(CmdBuffer->IsSubmitted());
	bool bSuccess = Device.GetFenceManager().WaitForFence(CmdBuffer->Fence, (uint64)(TimeInSecondsToWait * 1e9));
	check(bSuccess);
	CmdBuffer->RefreshFenceStatus();
}

void FVulkanContextCommon::AddQueryPoolForReset(VkQueryPool QueryPool, uint32 Size)
{
	FScopeLock ScopeLock(&Pool.CS);
	FQueryPoolReset QPR = { QueryPool, Size };
	PoolResets.Add(QPR);
}

void FVulkanContextCommon::FlushResetQueryPools()
{
	FScopeLock ScopeLock(&Pool.CS);
	if (PoolResets.Num())
	{
		FVulkanCommandBuffer* PoolResetCommandBuffer = nullptr;
		for (int32 Index = 0; Index < Pool.CmdBuffers.Num(); ++Index)
		{
			FVulkanCommandBuffer* CmdBuffer = Pool.CmdBuffers[Index];
			CmdBuffer->RefreshFenceStatus();
#if VULKAN_USE_DIFFERENT_POOL_CMDBUFFERS
			if (!CmdBuffer->bIsUploadOnly)
#endif
			{
				if (CmdBuffer->State == FVulkanCommandBuffer::EState::ReadyForBegin)
				{
					PoolResetCommandBuffer = CmdBuffer;
				}
			}
		}
		if (!PoolResetCommandBuffer)
		{
			PoolResetCommandBuffer = Pool.Create(false);
		}
		PoolResetCommandBuffer->Begin();

		VkCommandBuffer CommandBuffer = PoolResetCommandBuffer->GetHandle();
		for (FQueryPoolReset& QPR : PoolResets)
		{
			VulkanRHI::vkCmdResetQueryPool(CommandBuffer, QPR.Pool, 0, QPR.Size);
		}
		PoolResetCommandBuffer->End();
		Queue.Submit(PoolResetCommandBuffer);
		PoolResets.Empty();
	}
}

void FVulkanContextCommon::SubmitActiveCmdBuffer(TArrayView<VulkanRHI::FSemaphore*> SignalSemaphores)
{
	FScopeLock ScopeLock(&Pool.CS);
	FlushResetQueryPools();
	check(ActiveCmdBuffer);

	TArray<VkSemaphore, FConcurrentLinearArrayAllocator> SemaphoreHandles;
	SemaphoreHandles.Reserve(SignalSemaphores.Num() + 1);
	for (VulkanRHI::FSemaphore* Semaphore : SignalSemaphores)
	{
		SemaphoreHandles.Add(Semaphore->GetHandle());
	}

	if (!ActiveCmdBuffer->IsSubmitted() && ActiveCmdBuffer->HasBegun())
	{
		if (!ActiveCmdBuffer->IsOutsideRenderPass())
		{
			UE_LOG(LogVulkanRHI, Warning, TEXT("Forcing EndRenderPass() for submission"));
			ActiveCmdBuffer->EndRenderPass();
		}

		VulkanRHI::DebugHeavyWeightBarrier(ActiveCmdBuffer->GetHandle(), 8);

		ActiveCmdBuffer->End();

		Queue.Submit(ActiveCmdBuffer, SemaphoreHandles.Num(), SemaphoreHandles.GetData());

		ActiveCmdBuffer->SubmittedTime = FPlatformTime::Seconds();
	}

	ActiveCmdBuffer = nullptr;
}

void FVulkanContextCommon::SubmitActiveCmdBufferFromPresent(VulkanRHI::FSemaphore* SignalSemaphore)
{
	if (SignalSemaphore)
	{
		Queue.Submit(ActiveCmdBuffer, SignalSemaphore->GetHandle());
	}
	else
	{
		Queue.Submit(ActiveCmdBuffer);
	}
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

void FVulkanContextCommon::PrepareForNewActiveCommandBuffer()
{
	FScopeLock ScopeLock(&Pool.CS);

	for (int32 Index = 0; Index < Pool.CmdBuffers.Num(); ++Index)
	{
		FVulkanCommandBuffer* CmdBuffer = Pool.CmdBuffers[Index];
		CmdBuffer->RefreshFenceStatus();
#if VULKAN_USE_DIFFERENT_POOL_CMDBUFFERS
		if (!CmdBuffer->bIsUploadOnly)
#endif
		{
			if (CmdBuffer->State == FVulkanCommandBuffer::EState::ReadyForBegin || CmdBuffer->State == FVulkanCommandBuffer::EState::NeedReset)
			{
				ActiveCmdBuffer = CmdBuffer;
				ActiveCmdBuffer->Begin();
				return;
			}
			else
			{
				check(CmdBuffer->State == FVulkanCommandBuffer::EState::Submitted);
			}
		}
	}

	// All cmd buffers are being executed still
	ActiveCmdBuffer = Pool.Create(false);
	ActiveCmdBuffer->Begin();
}

#if (RHI_NEW_GPU_PROFILER == 0)
uint32 FVulkanContextCommon::CalculateGPUTime()
{
	uint32 Time = 0;
	for (int32 Index = 0; Index < Pool.CmdBuffers.Num(); ++Index)
	{
		FVulkanCommandBuffer* CmdBuffer = Pool.CmdBuffers[Index];
		if (CmdBuffer->HasValidTiming())
		{
			Time += CmdBuffer->Timing->GetTiming(false);
		}
	}
	return Time;
}
#endif // (RHI_NEW_GPU_PROFILER == 0)


FVulkanCommandListContext::FVulkanCommandListContext(FVulkanDynamicRHI* InRHI, FVulkanDevice& InDevice, FVulkanQueue& InQueue, FVulkanCommandListContext* InImmediate)
	: FVulkanContextCommon(InDevice, InQueue)
	, RHI(InRHI)
	, Immediate(InImmediate)
	, bSubmitAtNextSafePoint(false)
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
		PrepareForNewActiveCommandBuffer();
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
	if (Context)
	{
		Context->PrepareForNewActiveCommandBuffer();
	}
	else
	{
		// :todo-jn: locked to graphics queue for now
		Context = new FVulkanUploadContext(*Device, *Device->GetGraphicsQueue());
	}
	return Context;
}