// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Logging/LogMacros.h"
#include "RHIResources.h"

RHICORE_API DECLARE_LOG_CATEGORY_EXTERN(LogRHICore, Log, VeryVerbose);

namespace UE::RHICore
{

struct FResolveTextureInfo
{
	FResolveTextureInfo() = default;
	
	FResolveTextureInfo(
		FRHITexture* InSourceTexture,
		FRHITexture* InDestTexture,
		uint8 InMipLevel,
		int32 InArraySlice,
		FResolveRect InResolveRect)
		: SourceTexture(InSourceTexture)
		, DestTexture(InDestTexture)
		, MipLevel(InMipLevel)
		, ArraySlice(InArraySlice)
	{}

	FRHITexture* SourceTexture = nullptr;
	FRHITexture* DestTexture = nullptr;
	uint8 MipLevel = 0;
	int32 ArraySlice = -1;
	FResolveRect ResolveRect;
};

RHICORE_API void ResolveRenderPassTargets(const FRHIRenderPassInfo& Info, TFunction<void(FResolveTextureInfo)> Function);
RHICORE_API FRHIViewDesc::EDimension AdjustViewInfoDimensionForNarrowing(const FRHIViewDesc::FTexture::FViewInfo& ViewInfo, const FRHITextureDesc& TextureDesc);

RHICORE_API bool AreRayTracingShadersEnabled();

RHICORE_API bool AllowVendorDevice();

// Whether SM6 selection requires 64-bit typed atomics. Features that use them must check runtime support.
RHICORE_API bool IsAtomic64RequiredForSM6();

// Utility for RHIs to load the bindless configuration before ShaderPlatformConfig is initialized.
RHICORE_API ERHIBindlessConfiguration GetBindlessConfigurationOnStartup(EShaderPlatform Platform);

// -ForceBindlessDescriptorManagement: RHIs manage bindless descriptors even when the bindless configuration is Disabled, without binding heaps for shaders.
#if UE_BUILD_SHIPPING
inline bool IsBindlessDescriptorManagementForced(EShaderPlatform Platform)
{
	return false;
}
#else
RHICORE_API bool IsBindlessDescriptorManagementForced(EShaderPlatform Platform);
#endif

} //! UE::RHICore

