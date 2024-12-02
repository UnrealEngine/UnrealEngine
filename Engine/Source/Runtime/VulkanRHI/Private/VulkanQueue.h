// Copyright Epic Games, Inc. All Rights Reserved..

/*=============================================================================
	VulkanQueue.h: Private Vulkan RHI definitions.
=============================================================================*/

#pragma once

#include "VulkanConfiguration.h"
#include "VulkanBarriers.h"

class FVulkanDevice;
class FVulkanCommandBuffer;
class FVulkanCommandListContext;
class FVulkanLayoutManager;
class FVulkanPayload;

namespace VulkanRHI
{
	class FFence;
	class FSemaphore;
}

class FVulkanQueue
{
public:
	FVulkanQueue(FVulkanDevice& InDevice, uint32 InFamilyIndex);
	~FVulkanQueue();

	inline uint32 GetFamilyIndex() const
	{
		return FamilyIndex;
	}

	inline uint32 GetQueueIndex() const
	{
		return QueueIndex;
	}

	inline VkQueue GetHandle() const
	{
		return Queue;
	}

	inline void GetLastSubmittedInfo(FVulkanCommandBuffer*& OutCmdBuffer, uint64& OutFenceCounter) const
	{
		FScopeLock ScopeLock(&CS);
		OutCmdBuffer = LastSubmittedCmdBuffer;
		OutFenceCounter = LastSubmittedCmdBufferFenceCounter;
	}

	inline VkPipelineStageFlags GetSupportedStageBits() const
	{
		return SupportedStages;
	}

	inline FVulkanLayoutManager& GetLayoutManager()
	{
		return LayoutManager;
	}

	void NotifyDeletedImage(VkImage Image);

	uint64 GetLastSubmittedTimelineSemaphoreValue()
	{
		return NextTimelineSemaphoreValue - 1;
	}

	uint64 GetCompletedTimelineSemaphoreValue()
	{
		return CompletedTimelineSemaphoreValue;
	}

	void EnqueuePayload(FVulkanPayload* InPayload)
	{
		PendingSubmission.Enqueue(InPayload);
	}

	int32 SubmitQueuedPayloads(TSet<VkSemaphore>& SignaledSemas);
	int32 ProcessInterruptQueue(uint64 Timeout, uint64 UpToValue = 0);

private:
	void SubmitPayloads(TArrayView<FVulkanPayload*> Payloads, TSet<VkSemaphore>& InOutSignaledSemas);
	void Submit(TArrayView<VkSubmitInfo> InSubmitInfos, VulkanRHI::FFence* Fence);

	VkQueue Queue;
	uint32 FamilyIndex;
	uint32 QueueIndex;
	FVulkanDevice& Device;

	const bool bUseTimelineSemaphores;
	VulkanRHI::FSemaphore* TimelineSempahore = nullptr;
	uint64 NextTimelineSemaphoreValue = 2;
	uint64 CompletedTimelineSemaphoreValue = 1;

	mutable FCriticalSection CS;
	FVulkanCommandBuffer* LastSubmittedCmdBuffer;
	uint64 LastSubmittedCmdBufferFenceCounter;
	uint64 SubmitCounter;
	VkPipelineStageFlags SupportedStages;

	TQueue<FVulkanPayload*, EQueueMode::Mpsc> PendingSubmission;
	TQueue<FVulkanPayload*, EQueueMode::Spsc> PendingInterrupt;

	// Last known layouts submitted on this queue, used for defrag
	FVulkanLayoutManager LayoutManager;

	void UpdateLastSubmittedCommandBuffer(FVulkanCommandBuffer* CmdBuffer);
	void FillSupportedStageBits();
};
