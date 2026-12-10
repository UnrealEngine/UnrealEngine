// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Logging/LogMacros.h"
#include "RHIResources.h"

RHICORE_API DECLARE_LOG_CATEGORY_EXTERN(LogRHICore, Log, VeryVerbose);

enum class EShaderResourceUsageFlags : uint8;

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
// -ForceBindlessDescriptorManagement=<RayTracing|Minimal|All> also emulates the heap readers of that configuration, so lazy descriptor
// updates flush where they would in it. Minimal is emulated as ray tracing and shader bundle work.
#if UE_BUILD_SHIPPING
inline bool IsBindlessDescriptorManagementForced(EShaderPlatform Platform)
{
	return false;
}

inline ERHIBindlessConfiguration GetBindlessReaderConfiguration(ERHIBindlessConfiguration Configuration)
{
	return Configuration;
}

inline EShaderResourceUsageFlags GetFlushUsageFlags(EShaderResourceUsageFlags UsageFlags, EShaderFrequency Frequency)
{
	return UsageFlags;
}
#else
RHICORE_API bool IsBindlessDescriptorManagementForced(EShaderPlatform Platform);

// The configuration whose heap readers lazy descriptor updates follow: Configuration, or the emulated one when Configuration is Disabled.
RHICORE_API ERHIBindlessConfiguration GetBindlessReaderConfiguration(ERHIBindlessConfiguration Configuration);

// Usage flags for deciding whether work reads the bindless heap: UsageFlags, plus the bindless flags the shader would have in the emulated
// configuration. Never use the result for binding.
RHICORE_API EShaderResourceUsageFlags GetFlushUsageFlags(EShaderResourceUsageFlags UsageFlags, EShaderFrequency Frequency);
#endif

} //! UE::RHICore

