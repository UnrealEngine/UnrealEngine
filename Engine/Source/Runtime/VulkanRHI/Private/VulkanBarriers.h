// Copyright Epic Games, Inc. All Rights Reserved..

#pragma once

#include "Containers/Array.h"
#include "RHIPipeline.h"
#include "VulkanMemory.h"
#include "VulkanResources.h"
#include "VulkanThirdParty.h"

class FVulkanCommandBuffer;

struct FVulkanPipelineBarrier
{
	FVulkanPipelineBarrier() : Semaphore(nullptr)
	{}

	using MemoryBarrierArrayType = TArray<VkMemoryBarrier2, TInlineAllocator<1>>;
	using ImageBarrierArrayType = TArray<VkImageMemoryBarrier2, TInlineAllocator<2>>;
	using BufferBarrierArrayType = TArray<VkBufferMemoryBarrier2>;

	ERHIPipeline SrcPipelines, DstPipelines;
	MemoryBarrierArrayType MemoryBarriers;
	ImageBarrierArrayType ImageBarriers;
	BufferBarrierArrayType BufferBarriers;
	VulkanRHI::FSemaphore* Semaphore;

	// We need to keep the texture pointers around, because we need to call OnTransitionResource on them, and we need mip and layer counts for the tracking code.
	struct ImageBarrierExtraData
	{
		FVulkanTexture* BaseTexture = nullptr;
		VkImageLayout OtherPlaneLayout = VK_IMAGE_LAYOUT_MAX_ENUM;
		bool IsAliasingBarrier = false;
	};
	TArray<ImageBarrierExtraData, TInlineAllocator<2>> ImageBarrierExtras;

	void AddMemoryBarrier(VkAccessFlags SrcAccessFlags, VkAccessFlags DstAccessFlags, VkPipelineStageFlags SrcStageMask, VkPipelineStageFlags DstStageMask);
	void AddFullImageLayoutTransition(const FVulkanTexture& Texture, VkImageLayout SrcLayout, VkImageLayout DstLayout);
	void AddImageLayoutTransition(VkImage Image, VkImageLayout SrcLayout, VkImageLayout DstLayout, const VkImageSubresourceRange& SubresourceRange);
	void AddImageAccessTransition(const FVulkanTexture& Surface, ERHIAccess SrcAccess, ERHIAccess DstAccess, const VkImageSubresourceRange& SubresourceRange, VkImageLayout& InOutLayout);
	void Execute(VkCommandBuffer CmdBuffer);
	void Execute(FVulkanCommandBuffer* CmdBuffer);

	static VkImageSubresourceRange MakeSubresourceRange(VkImageAspectFlags AspectMask, uint32 FirstMip = 0, uint32 NumMips = VK_REMAINING_MIP_LEVELS, uint32 FirstLayer = 0, uint32 NumLayers = VK_REMAINING_ARRAY_LAYERS);

	// Predetermined layouts for given RHIAccess
	static VkImageLayout GetDefaultLayout(const FVulkanTexture& VulkanTexture, ERHIAccess DesiredAccess);
	static VkImageLayout GetDepthOrStencilLayout(ERHIAccess Access);
};
