// Copyright Epic Games, Inc. All Rights Reserved.

#include "VulkanContext.h"
#include "VulkanCommandBuffer.h"
#include "VulkanMemory.h"
#include "VulkanResources.h"
#include "VulkanRHIPrivate.h"
#include "VulkanDevice.h"
#include "VulkanPendingState.h"

static int32 GVulkanUploadCmdBufferSemaphore = 0;	// despite this behavior being more correct, default to off to avoid changing the existing (as of UE 4.24) behavior
static FAutoConsoleVariableRef CVarVulkanPreventOverlapWithUpload(
	TEXT("r.Vulkan.UploadCmdBufferSemaphore"),
	GVulkanUploadCmdBufferSemaphore,
	TEXT("Whether command buffers for uploads and graphics can be executed simultaneously.\n")
	TEXT(" 0: The buffers are submitted without any synch(default)\n")
	TEXT(" 1: Graphics buffers will not overlap with the upload buffers"),
	ECVF_ReadOnly
);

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

	if (GVulkanUploadCmdBufferSemaphore)
	{
		ActiveCmdBufferSemaphore = new VulkanRHI::FSemaphore(Device);
	}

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

void FVulkanContextCommon::SubmitUploadCmdBuffer(uint32 NumSignalSemaphores, VkSemaphore* SignalSemaphores)
{
	FScopeLock ScopeLock(&Pool.CS);
	check(UploadCmdBuffer);
	check(UploadCmdBuffer->CurrentDescriptorPoolSetContainer == nullptr);
	if (!UploadCmdBuffer->IsSubmitted() && UploadCmdBuffer->HasBegun())
	{
		check(UploadCmdBuffer->IsOutsideRenderPass());

		VulkanRHI::DebugHeavyWeightBarrier(UploadCmdBuffer->GetHandle(), 4);

		UploadCmdBuffer->End();

		if (GVulkanUploadCmdBufferSemaphore)
		{
			// Add semaphores associated with the recent active cmdbuf(s), if any. That will prevent
			// the overlap, delaying execution of this cmdbuf until the graphics one(s) is complete.
			for (VulkanRHI::FSemaphore* WaitForThis : RenderingCompletedSemaphores)
			{
				UploadCmdBuffer->AddWaitSemaphore(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, WaitForThis);
			}

			if (NumSignalSemaphores == 0)
			{
				checkf(UploadCmdBufferSemaphore != nullptr, TEXT("FVulkanContextCommon::SubmitUploadCmdBuffer: upload command buffer does not have an associated completion semaphore."));
				VkSemaphore Sema = UploadCmdBufferSemaphore->GetHandle();
				Queue.Submit(UploadCmdBuffer, 1, &Sema);
				UploadCompletedSemaphores.Add(UploadCmdBufferSemaphore);
				UploadCmdBufferSemaphore = nullptr;
			}
			else
			{
				TArray<VkSemaphore, TInlineAllocator<16>> CombinedSemaphores;
				CombinedSemaphores.Add(UploadCmdBufferSemaphore->GetHandle());
				CombinedSemaphores.Append(SignalSemaphores, NumSignalSemaphores);
				Queue.Submit(UploadCmdBuffer, CombinedSemaphores.Num(), CombinedSemaphores.GetData());
			}
			// the buffer will now hold on to the wait semaphores, so we can clear them here
			RenderingCompletedSemaphores.Empty();
		}
		else
		{
			Queue.Submit(UploadCmdBuffer, NumSignalSemaphores, SignalSemaphores);
		}

		UploadCmdBuffer->SubmittedTime = FPlatformTime::Seconds();
	}

	UploadCmdBuffer = nullptr;
}

void FVulkanContextCommon::SubmitActiveCmdBuffer(TArrayView<VulkanRHI::FSemaphore*> SignalSemaphores)
{
	FScopeLock ScopeLock(&Pool.CS);
	FlushResetQueryPools();
	check(!UploadCmdBuffer);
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

		if (GVulkanUploadCmdBufferSemaphore)
		{
			checkf(ActiveCmdBufferSemaphore != nullptr, TEXT("FVulkanContextCommon::SubmitUploadCmdBuffer: graphics command buffer does not have an associated completion semaphore."));

			// Add semaphores associated with the recent upload cmdbuf(s), if any. That will prevent
			// the overlap, delaying execution of this cmdbuf until upload one(s) are complete.
			for (VulkanRHI::FSemaphore* UploadCompleteSema : UploadCompletedSemaphores)
			{
				ActiveCmdBuffer->AddWaitSemaphore(VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, UploadCompleteSema);
			}

			SemaphoreHandles.Add(ActiveCmdBufferSemaphore->GetHandle());
			Queue.Submit(ActiveCmdBuffer, SemaphoreHandles.Num(), SemaphoreHandles.GetData());

			RenderingCompletedSemaphores.Add(ActiveCmdBufferSemaphore);
			ActiveCmdBufferSemaphore = nullptr;

			// the buffer will now hold on to the wait semaphores, so we can clear them here
			UploadCompletedSemaphores.Empty();
		}
		else
		{
			Queue.Submit(ActiveCmdBuffer, SemaphoreHandles.Num(), SemaphoreHandles.GetData());
		}
		ActiveCmdBuffer->SubmittedTime = FPlatformTime::Seconds();
	}

	ActiveCmdBuffer = nullptr;
	if (GVulkanUploadCmdBufferSemaphore && ActiveCmdBufferSemaphore != nullptr)
	{
		// most likely we didn't submit as it wasn't begun
		check(ActiveCmdBufferSemaphore->GetRefCount() == 0);
		delete ActiveCmdBufferSemaphore;
		ActiveCmdBufferSemaphore = nullptr;
	}
}

void FVulkanContextCommon::SubmitActiveCmdBufferFromPresent(VulkanRHI::FSemaphore* SignalSemaphore)
{
	if (GVulkanUploadCmdBufferSemaphore)
	{
		// unlike more advanced regular SACB(), this is just a wrapper
		// around Queue.Submit() to avoid rewriting the logic in Present
		if (SignalSemaphore)
		{
			VkSemaphore SignalThis[2] =
			{
				SignalSemaphore->GetHandle(),
				ActiveCmdBufferSemaphore->GetHandle()
			};

			Queue.Submit(ActiveCmdBuffer, UE_ARRAY_COUNT(SignalThis), SignalThis);
		}
		else
		{
			VkSemaphore SignalThis = ActiveCmdBufferSemaphore->GetHandle();
			Queue.Submit(ActiveCmdBuffer, 1, &SignalThis);
		}

		RenderingCompletedSemaphores.Add(ActiveCmdBufferSemaphore);
		ActiveCmdBufferSemaphore = nullptr;
	}
	else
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
	check(!UploadCmdBuffer);

	if (GVulkanUploadCmdBufferSemaphore)
	{
		// create a completion semaphore
		checkf(ActiveCmdBufferSemaphore == nullptr, TEXT("FVulkanContextCommon::PrepareForNewActiveCommandBuffer: a semaphore from the previous active buffer has been leaked."));
		ActiveCmdBufferSemaphore = new VulkanRHI::FSemaphore(Device);
	}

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

FVulkanCommandBuffer* FVulkanContextCommon::GetUploadCmdBuffer()
{
	FScopeLock ScopeLock(&Pool.CS);
	if (!UploadCmdBuffer)
	{
		if (GVulkanUploadCmdBufferSemaphore)
		{
			// create a completion semaphore
			checkf(UploadCmdBufferSemaphore == nullptr, TEXT("FVulkanContextCommon::GetUploadCmdBuffer: a semaphore from the previous upload buffer has been leaked."));
			UploadCmdBufferSemaphore = new VulkanRHI::FSemaphore(Device);
		}

		for (int32 Index = 0; Index < Pool.CmdBuffers.Num(); ++Index)
		{
			FVulkanCommandBuffer* CmdBuffer = Pool.CmdBuffers[Index];
			CmdBuffer->RefreshFenceStatus();
#if VULKAN_USE_DIFFERENT_POOL_CMDBUFFERS
			if (CmdBuffer->bIsUploadOnly)
#endif
			{
				if (CmdBuffer->State == FVulkanCommandBuffer::EState::ReadyForBegin || CmdBuffer->State == FVulkanCommandBuffer::EState::NeedReset)
				{
					UploadCmdBuffer = CmdBuffer;
					UploadCmdBuffer->Begin();
					return UploadCmdBuffer;
				}
			}
		}

		// All cmd buffers are being executed still
		UploadCmdBuffer = Pool.Create(true);
		UploadCmdBuffer->Begin();
	}

	return UploadCmdBuffer;
}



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