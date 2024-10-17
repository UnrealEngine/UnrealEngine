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

namespace VulkanRHI
{
	class FFence;
	class FSemaphore;
}

class FVulkanQueue
{
public:
	FVulkanQueue(FVulkanDevice* InDevice, uint32 InFamilyIndex);
	~FVulkanQueue();

	inline uint32 GetFamilyIndex() const
	{
		return FamilyIndex;
	}

	inline uint32 GetQueueIndex() const
	{
		return QueueIndex;
	}

	void Submit(FVulkanCommandBuffer* CmdBuffer, uint32 NumSignalSemaphores = 0, VkSemaphore* SignalSemaphores = nullptr);

	inline void Submit(FVulkanCommandBuffer* CmdBuffer, VkSemaphore SignalSemaphore)
	{
		Submit(CmdBuffer, 1, &SignalSemaphore);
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

	inline uint64 GetSubmitCount() const
	{
		return SubmitCounter;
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

private:
	VkQueue Queue;
	uint32 FamilyIndex;
	uint32 QueueIndex;
	FVulkanDevice* Device;

	mutable FCriticalSection CS;
	FVulkanCommandBuffer* LastSubmittedCmdBuffer;
	uint64 LastSubmittedCmdBufferFenceCounter;
	uint64 SubmitCounter;
	VkPipelineStageFlags SupportedStages;

	// Last known layouts submitted on this queue, used for defrag
	FVulkanLayoutManager LayoutManager;

	void UpdateLastSubmittedCommandBuffer(FVulkanCommandBuffer* CmdBuffer);
	void FillSupportedStageBits();
};
