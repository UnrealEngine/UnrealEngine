// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VulkanResources.h"

// Translation from RHI view descriptions to Vulkan descriptors, shared by the views and descriptor ranges.
namespace UE::VulkanViewUtils
{
	ERHIDescriptorType GetSRVDescriptorType(const FRHIViewDesc& ViewDesc);
	ERHIDescriptorType GetUAVDescriptorType(const FRHIViewDesc& ViewDesc);

	FVulkanTextureViewDesc TranslateDesc(FVulkanTexture* Texture, const FRHIViewDesc::FTextureSRV::FViewInfo& Info);
	FVulkanTextureViewDesc TranslateDesc(FVulkanTexture* Texture, const FRHIViewDesc::FTextureUAV::FViewInfo& Info);

	// Offset applies to the FVulkanBuffer and does not include its internal allocation offset.
	VkBufferViewCreateInfo TranslateTypedBufferDesc(FVulkanDevice& Device, FVulkanBuffer* Buffer, EPixelFormat Format, uint32 Offset, uint32 Size);

	uint32 GetStructuredBufferViewSize(FVulkanBuffer* Buffer, uint32 Size);

	// VkImageViewCreateInfo with storage for its pNext chain, so it cannot be copied.
	struct FImageViewCreateInfo
	{
		FImageViewCreateInfo(FVulkanDevice& Device, VkImage Image, const FVulkanTextureViewDesc& ViewDesc);
		UE_NONCOPYABLE(FImageViewCreateInfo);

		VkImageViewCreateInfo ViewInfo;

	private:
		VkImageViewASTCDecodeModeEXT DecodeMode;
		VkSamplerYcbcrConversionInfo SamplerYcbcrConversionInfo;
		VkImageViewUsageCreateInfo ImageViewUsageCreateInfo;
	};

	// Descriptor heaps build the descriptor from CreateInfo, descriptor buffers from ImageView.
	void WriteImageDescriptor(FVulkanDevice& Device, const FVulkanContextArray& Contexts, FRHIDescriptorHandle Handle, const FImageViewCreateInfo& CreateInfo,
		VkImageView ImageView, bool bImmediateUpdate);
}
