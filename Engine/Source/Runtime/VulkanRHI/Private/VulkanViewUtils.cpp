// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VulkanViewUtils.h"
#include "VulkanRHIPrivate.h"
#include "VulkanBindlessDescriptorManager.h"
#include "VulkanDevice.h"

static VkImageViewType GetVkImageViewTypeForDimensionSRV(FRHIViewDesc::EDimension DescDimension, VkImageViewType TextureViewType)
{
	switch (DescDimension)
	{
	case FRHIViewDesc::EDimension::Texture2D:        return VK_IMAGE_VIEW_TYPE_2D;
	case FRHIViewDesc::EDimension::Texture2DArray:   return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	case FRHIViewDesc::EDimension::Texture3D:        return VK_IMAGE_VIEW_TYPE_3D;
	case FRHIViewDesc::EDimension::TextureCube:      return VK_IMAGE_VIEW_TYPE_CUBE;
	case FRHIViewDesc::EDimension::TextureCubeArray: return VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
	case FRHIViewDesc::EDimension::Unknown:          return TextureViewType;
	default: break;
	}

	checkf(false, TEXT("Unknown texture dimension value!"));
	return VK_IMAGE_VIEW_TYPE_MAX_ENUM;
}

static VkImageViewType GetVkImageViewTypeForDimensionUAV(FRHIViewDesc::EDimension DescDimension, VkImageViewType TextureViewType)
{
	switch (DescDimension)
	{
	case FRHIViewDesc::EDimension::Texture2D:        return VK_IMAGE_VIEW_TYPE_2D;
	case FRHIViewDesc::EDimension::Texture2DArray:   return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	case FRHIViewDesc::EDimension::Texture3D:        return VK_IMAGE_VIEW_TYPE_3D;
	case FRHIViewDesc::EDimension::TextureCube:      return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	case FRHIViewDesc::EDimension::TextureCubeArray: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	case FRHIViewDesc::EDimension::Unknown:          return TextureViewType;
	default: break;
	}

	checkf(false, TEXT("Unknown texture dimension value!"));
	return VK_IMAGE_VIEW_TYPE_MAX_ENUM;

}

static void GetCubeAdjustedArrayRange(FVulkanTexture* Texture, FRHIViewDesc::EDimension Dimension, FRHIRange16 ArrayRange, uint32& OutArrayFirst, uint32& OutArrayNum)
{
	OutArrayFirst = ArrayRange.First;
	OutArrayNum = ArrayRange.Num;
	if (Dimension == FRHIViewDesc::EDimension::TextureCube || Dimension == FRHIViewDesc::EDimension::TextureCubeArray)
	{
		OutArrayFirst *= 6;
		OutArrayNum *= 6;
		checkf((OutArrayFirst + OutArrayNum) <= Texture->GetNumberOfArrayLevels(), TEXT("View extends beyond original cube texture level count!"));
	}
}

ERHIDescriptorType UE::VulkanViewUtils::GetSRVDescriptorType(const FRHIViewDesc& ViewDesc)
{
	if (ViewDesc.IsTexture())
	{
		// Sampled images aren't supported in R64, shadercompiler patches them to storage image
		if (ViewDesc.Texture.SRV.Format == PF_R64_UINT)
		{
			return ERHIDescriptorType::TextureUAV;
		}

		return ERHIDescriptorType::TextureSRV;
	}

	switch (ViewDesc.Buffer.SRV.BufferType)
	{
	case FRHIViewDesc::EBufferType::Raw:
	case FRHIViewDesc::EBufferType::Structured:
		return ERHIDescriptorType::BufferUAV;

	case FRHIViewDesc::EBufferType::Typed:
		return ERHIDescriptorType::TypedBufferSRV;

	case FRHIViewDesc::EBufferType::AccelerationStructure:
		return ERHIDescriptorType::AccelerationStructure;

	default:
		checkNoEntry();
		return ERHIDescriptorType::Invalid;
	}
}

ERHIDescriptorType UE::VulkanViewUtils::GetUAVDescriptorType(const FRHIViewDesc& ViewDesc)
{
	if (ViewDesc.IsTexture())
	{
		return ERHIDescriptorType::TextureUAV;
	}

	switch (ViewDesc.Buffer.UAV.BufferType)
	{
	case FRHIViewDesc::EBufferType::Raw:
	case FRHIViewDesc::EBufferType::Structured:
		return ERHIDescriptorType::BufferUAV;

	case FRHIViewDesc::EBufferType::Typed:
		return ERHIDescriptorType::TypedBufferUAV;

	case FRHIViewDesc::EBufferType::AccelerationStructure:
		return ERHIDescriptorType::AccelerationStructure;

	default:
		checkNoEntry();
		return ERHIDescriptorType::Invalid;
	}
}

FVulkanTextureViewDesc UE::VulkanViewUtils::TranslateDesc(FVulkanTexture* Texture, const FRHIViewDesc::FTextureSRV::FViewInfo& Info)
{
	uint32 ArrayFirst;
	uint32 ArrayNum;
	GetCubeAdjustedArrayRange(Texture, Info.Dimension, Info.ArrayRange, ArrayFirst, ArrayNum);

	FVulkanTextureViewDesc VulkanViewDesc;
	VulkanViewDesc.ViewType = GetVkImageViewTypeForDimensionSRV(Info.Dimension, Texture->GetViewType());
	VulkanViewDesc.AspectFlags = Texture->GetPartialAspectMask();
	VulkanViewDesc.UEFormat = Info.Format;
	// Decoded volumes keep the original UEFormat so their component mapping still applies.
	// Decoded volumes of formats without an sRGB variant (EAC) are stored linear.
	const bool bDecodedVolume = Texture->IsDecodedVolume();
	const bool bViewSRGB = Info.bSRGB && (!bDecodedVolume || UEToVkTextureFormat(Info.Format, true) != UEToVkTextureFormat(Info.Format, false));
	VulkanViewDesc.Format = UEToVkTextureFormat(bDecodedVolume ? FVulkanDevice::GetVolumeDecodedFormat(Info.Format) : Info.Format, bViewSRGB);
	VulkanViewDesc.FirstMip = Info.MipRange.First;
	VulkanViewDesc.NumMips = Info.MipRange.Num;
	VulkanViewDesc.ArraySliceIndex = ArrayFirst;
	VulkanViewDesc.NumArraySlices = ArrayNum;
	VulkanViewDesc.bUseIdentitySwizzle = false;

	// Remove storage bit from usage flags for SRVs
	VulkanViewDesc.ImageUsageFlags = Texture->ImageUsageFlags & ~VK_IMAGE_USAGE_STORAGE_BIT;
	return VulkanViewDesc;
}

FVulkanTextureViewDesc UE::VulkanViewUtils::TranslateDesc(FVulkanTexture* Texture, const FRHIViewDesc::FTextureUAV::FViewInfo& Info)
{
	uint32 ArrayFirst;
	uint32 ArrayNum;
	GetCubeAdjustedArrayRange(Texture, Info.Dimension, Info.ArrayRange, ArrayFirst, ArrayNum);

	FVulkanTextureViewDesc VulkanViewDesc;
	VulkanViewDesc.ViewType = GetVkImageViewTypeForDimensionUAV(Info.Dimension, Texture->GetViewType());
	VulkanViewDesc.AspectFlags = Texture->GetPartialAspectMask();
	VulkanViewDesc.UEFormat = Info.Format;
	VulkanViewDesc.Format = UEToVkTextureFormat(Info.Format, false);
	VulkanViewDesc.FirstMip = Info.MipLevel;
	VulkanViewDesc.NumMips = 1;
	VulkanViewDesc.ArraySliceIndex = ArrayFirst;
	VulkanViewDesc.NumArraySlices = ArrayNum;
	VulkanViewDesc.bUseIdentitySwizzle = true;
	return VulkanViewDesc;
}

VkBufferViewCreateInfo UE::VulkanViewUtils::TranslateTypedBufferDesc(FVulkanDevice& Device, FVulkanBuffer* Buffer, EPixelFormat UEFormat, uint32 Offset, uint32 Size)
{
	check(UEFormat != PF_Unknown);
	const VkFormat Format = GVulkanBufferFormat[UEFormat];
	check(Format != VK_FORMAT_UNDEFINED);

	VkBufferViewCreateInfo ViewInfo;
	ZeroVulkanStruct(ViewInfo, VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO);
	ViewInfo.buffer = Buffer->GetHandle();
	ViewInfo.offset = Buffer->GetOffset() + Offset;
	ViewInfo.format = Format;

	const uint32 TypeSize = VulkanRHI::GetNumBitsPerPixel(Format) / 8u;
	// View size has to be a multiple of element size
	// Commented out because there are multiple places in the high level rendering code which re-purpose buffers for a new format while there are still
	// views with the old format lying around, and then lock them with a size computed based on the new stride, triggering this assert when the old views
	// are re-created. These places need to be fixed before re-enabling this check (UE-211785).
	//check(IsAligned(Size, TypeSize));

	//#todo-rco: Revisit this if buffer views become VK_BUFFER_USAGE_STORAGE_BUFFER_BIT instead of VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT
	const VkPhysicalDeviceLimits& Limits = Device.GetLimits();
	const uint64 MaxSize = (uint64)Limits.maxTexelBufferElements * TypeSize;
	ViewInfo.range = FMath::Min<uint64>(Size, MaxSize);
	// TODO: add a check() for exceeding MaxSize, to catch code which blindly makes views without checking the platform limits.

	check(Buffer->GetBufferUsageFlags() & (VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT));
	check(IsAligned(Offset, Limits.minTexelBufferOffsetAlignment));

	return ViewInfo;
}

uint32 UE::VulkanViewUtils::GetStructuredBufferViewSize(FVulkanBuffer* Buffer, uint32 Size)
{
	// :todo-jn: Volatile buffers use temporary allocations that can be smaller than the buffer creation size.  Check if the savings are still worth it.
	if (Buffer->IsVolatile())
	{
		return FMath::Min<uint64>(Size, Buffer->GetCurrentSize());
	}

	return Size;
}

UE::VulkanViewUtils::FImageViewCreateInfo::FImageViewCreateInfo(FVulkanDevice& Device, VkImage Image, const FVulkanTextureViewDesc& ViewDesc)
{
	ZeroVulkanStruct(ViewInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
	ViewInfo.image = Image;
	ViewInfo.viewType = ViewDesc.ViewType;
	ViewInfo.format = ViewDesc.Format;

#if VULKAN_SUPPORTS_ASTC_DECODE_MODE
	if (Device.GetOptionalExtensions().HasEXTASTCDecodeMode && IsAstcLdrFormat(ViewDesc.Format) && !IsAstcSrgbFormat(ViewDesc.Format))
	{
		ZeroVulkanStruct(DecodeMode, VK_STRUCTURE_TYPE_IMAGE_VIEW_ASTC_DECODE_MODE_EXT);
		DecodeMode.decodeMode = VK_FORMAT_R8G8B8A8_UNORM;
		DecodeMode.pNext = ViewInfo.pNext;
		ViewInfo.pNext = &DecodeMode;
	}
#endif

	if (ViewDesc.SamplerYcbcrConversion)
	{
		ZeroVulkanStruct(SamplerYcbcrConversionInfo, VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO);
		SamplerYcbcrConversionInfo.conversion = ViewDesc.SamplerYcbcrConversion;
		SamplerYcbcrConversionInfo.pNext = ViewInfo.pNext;
		ViewInfo.pNext = &SamplerYcbcrConversionInfo;
	}

	if (ViewDesc.bUseIdentitySwizzle)
	{
		ViewInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
		ViewInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
		ViewInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
		ViewInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
	}
	else
	{
		ViewInfo.components = Device.GetFormatComponentMapping(ViewDesc.UEFormat);
	}

	ViewInfo.subresourceRange.aspectMask = ViewDesc.AspectFlags;
	ViewInfo.subresourceRange.baseMipLevel = ViewDesc.FirstMip;
	ensure(ViewDesc.NumMips != 0xFFFFFFFF);
	ViewInfo.subresourceRange.levelCount = ViewDesc.NumMips;

	ensure(ViewDesc.ArraySliceIndex != 0xFFFFFFFF);
	ensure(ViewDesc.NumArraySlices != 0xFFFFFFFF);
	ViewInfo.subresourceRange.baseArrayLayer = ViewDesc.ArraySliceIndex;
	ViewInfo.subresourceRange.layerCount = ViewDesc.NumArraySlices;

	//HACK.  DX11 on PC currently uses a D24S8 depthbuffer and so needs an X24_G8 SRV to visualize stencil.
	//So take that as our cue to visualize stencil.  In the future, the platform independent code will have a real format
	//instead of PF_DepthStencil, so the cross-platform code could figure out the proper format to pass in for this.
	if (ViewDesc.UEFormat == PF_X24_G8)
	{
		ensure((ViewInfo.format == (VkFormat)GPixelFormats[PF_DepthStencil].PlatformFormat) && (ViewInfo.format != VK_FORMAT_UNDEFINED));
		ViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
	}

	// Inform the driver the view will only be used with a subset of usage flags (to help performance and/or compatibility)
	if (ViewDesc.ImageUsageFlags != 0)
	{
		ZeroVulkanStruct(ImageViewUsageCreateInfo, VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO);
		ImageViewUsageCreateInfo.usage = ViewDesc.ImageUsageFlags;

		ImageViewUsageCreateInfo.pNext = (void*)ViewInfo.pNext;
		ViewInfo.pNext = &ImageViewUsageCreateInfo;
	}
}

void UE::VulkanViewUtils::WriteImageDescriptor(FVulkanDevice& Device, const FVulkanContextArray& Contexts, FRHIDescriptorHandle Handle, const FImageViewCreateInfo& CreateInfo,
	VkImageView ImageView, bool bImmediateUpdate)
{
	FVulkanBindlessDescriptorManager* BindlessDescriptorManager = Device.GetBindlessDescriptorManager();
	const bool bIsDepthStencil = VKHasAnyFlags(CreateInfo.ViewInfo.subresourceRange.aspectMask, (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));

	if (BindlessDescriptorManager->UseDescriptorHeaps())
	{
		const VkImageDescriptorInfoEXT ImageDescriptorInfo = {
			.sType = VK_STRUCTURE_TYPE_IMAGE_DESCRIPTOR_INFO_EXT,
			.pNext = nullptr,
			.pView = &CreateInfo.ViewInfo,
			.layout = (Handle.GetType() == ERHIDescriptorType::TextureUAV) ? VK_IMAGE_LAYOUT_GENERAL : bIsDepthStencil ? VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
		};

		BindlessDescriptorManager->UpdateDescriptor(Contexts, Handle, ImageDescriptorInfo, bImmediateUpdate);
	}
	else
	{
		check(ImageView != VK_NULL_HANDLE);
		BindlessDescriptorManager->UpdateDescriptor(Contexts, Handle, ImageView, bIsDepthStencil, bImmediateUpdate);
	}
}
