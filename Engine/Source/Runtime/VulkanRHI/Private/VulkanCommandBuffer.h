// Copyright Epic Games, Inc. All Rights Reserved..

/*=============================================================================
	VulkanCommandBuffer.h: Private Vulkan RHI definitions.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "VulkanConfiguration.h"
#include "VulkanBarriers.h"

extern int32 GVulkanProfileCmdBuffers;
extern int32 GVulkanUseCmdBufferTimingForGPUTime;

class FVulkanDevice;
class FVulkanCommandBufferPool;
class FVulkanContextCommon;
class FVulkanRenderTargetLayout;
class FVulkanQueue;
class FVulkanDescriptorPoolSetContainer;
class FVulkanGPUTiming;

namespace VulkanRHI
{
	class FFence;
	class FSemaphore;
}

class FVulkanCommandBuffer
{
protected:
	friend class FVulkanCommandBufferPool;
	friend class FVulkanQueue;

	FVulkanCommandBuffer(FVulkanDevice& InDevice, FVulkanCommandBufferPool* InCommandBufferPool);
	~FVulkanCommandBuffer();

public:
	FVulkanCommandBufferPool* GetOwner()
	{
		return CommandBufferPool;
	}

	bool IsInsideRenderPass() const
	{
		return State == EState::IsInsideRenderPass;
	}

	bool IsOutsideRenderPass() const
	{
		return State == EState::IsInsideBegin;
	}

	bool HasBegun() const
	{
		return State == EState::IsInsideBegin || State == EState::IsInsideRenderPass;
	}

	bool HasEnded() const
	{
		return State == EState::HasEnded;
	}

	bool IsSubmitted() const
	{
		return State == EState::Submitted;
	}

	bool IsAllocated() const
	{
		return State != EState::NotAllocated;
	}

	VkCommandBuffer GetHandle()
	{
		return CommandBufferHandle;
	}

	volatile uint64 GetFenceSignaledCounter() const
	{
		return FenceSignaledCounter;
	}

	volatile uint64 GetSubmittedTimelineValue() const
	{
		return SubmittedTimelineValue;
	}

	FVulkanLayoutManager& GetLayoutManager()
	{
		return LayoutManager;
	}

	void Begin();
	void End();

	enum class EState : uint8
	{
		ReadyForBegin,
		IsInsideBegin,
		IsInsideRenderPass,
		HasEnded,
		Submitted,
		NotAllocated,
		NeedReset,
	};

	TArray<VkViewport, TInlineAllocator<2>> CurrentViewports;
	TArray<VkRect2D, TInlineAllocator<2>> CurrentScissors;
	uint32 CurrentStencilRef;
	EState State;
	uint8 bNeedsDynamicStateSet			: 1;
	uint8 bHasPipeline					: 1;
	uint8 bHasViewport					: 1;
	uint8 bHasScissor					: 1;
	uint8 bHasStencilRef				: 1;

	// You never want to call Begin/EndRenderPass directly as it will mess up the layout manager.
	void BeginRenderPass(const FVulkanRenderTargetLayout& Layout, class FVulkanRenderPass* RenderPass, class FVulkanFramebuffer* Framebuffer, const VkClearValue* AttachmentClearValues);
	void EndRenderPass();

	//#todo-rco: Hide this
	FVulkanDescriptorPoolSetContainer* CurrentDescriptorPoolSetContainer = nullptr;

	bool AcquirePoolSetAndDescriptorsIfNeeded(const class FVulkanDescriptorSetsLayout& Layout, bool bNeedDescriptors, VkDescriptorSet* OutDescriptors);


	struct PendingQuery
	{
		uint64 Index;
		uint64 Count;
		VkBuffer BufferHandle;
		VkQueryPool PoolHandle;
		bool bBlocking;
	};
	void AddPendingTimestampQuery(uint64 Index, uint64 Count, VkQueryPool PoolHandle, VkBuffer BufferHandle, bool bBlocking);

	// Public immutable reference to be accessed directly
	FVulkanDevice& Device;

private:
	VkCommandBuffer CommandBufferHandle;
	double SubmittedTime = 0.0f;

	TArray<PendingQuery> PendingTimestampQueries;

	volatile uint64 FenceSignaledCounter = 0;
	volatile uint64 SubmittedTimelineValue = 0;

	void ResetFenceStatus();

	FVulkanCommandBufferPool* CommandBufferPool;

	uint64 LastValidTiming;

	void AcquirePoolSetContainer();

	void AllocMemory();
	void FreeMemory();

	FVulkanLayoutManager LayoutManager;

public:
	//#todo-rco: Hide this
	TMap<uint32, class FVulkanTypedDescriptorPoolSet*> TypedDescriptorPoolSets;

	friend class FVulkanDynamicRHI;
	friend FVulkanLayoutManager;
	friend FVulkanContextCommon;
};

class FVulkanCommandBufferPool
{
public:
	FVulkanCommandBufferPool(FVulkanDevice& InDevice, FVulkanContextCommon& InContext);
	~FVulkanCommandBufferPool();

	VkCommandPool GetHandle() const
	{
		return Handle;
	}

	FCriticalSection* GetCS()
	{
		return &CS;
	}

	void FreeUnusedCmdBuffers(FVulkanQueue* Queue, bool bTrimMemory);

	FVulkanContextCommon& GetContext()
	{
		return Context;
	}

private:
	FVulkanDevice& Device;
	FVulkanContextCommon& Context;

	VkCommandPool Handle;

	TArray<FVulkanCommandBuffer*> CmdBuffers;
	TArray<FVulkanCommandBuffer*> FreeCmdBuffers;

	FCriticalSection CS;

	FVulkanCommandBuffer* Create();

	void Create(uint32 QueueFamilyIndex);

	friend FVulkanContextCommon;
};
