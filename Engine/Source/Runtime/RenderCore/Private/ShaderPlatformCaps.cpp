// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShaderPlatformCaps.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "RenderUtils.h"
#include "Serialization/ShaderKeyGenerator.h"
#include "ShaderCore.h"

FShaderPlatformCaps GetShaderPlatformCaps(EShaderPlatform Platform)
{
	check(Platform < SP_NumPlatforms && FDataDrivenShaderPlatformInfo::IsValid(Platform));

	FShaderPlatformCaps Caps;
	Caps.bMobileRenderer = IsMobilePlatform(Platform);
	// Mobile settings only describe the mobile renderer; leaving them unset elsewhere keeps them out of desktop shader map keys.
	Caps.bMobileDeferredShading = Caps.bMobileRenderer && IsMobileDeferredShadingEnabled(Platform);
	Caps.bMobileGBufferCustomData = Caps.bMobileRenderer && MobileUsesGBufferCustomData(Platform);
	Caps.bTileLocalAccess = RHISupportsTileLocalAccess(Platform);

	// The mobile renderer compiles FORWARD_SHADING as !MOBILE_DEFERRED_SHADING; with framebuffer fetch allowed the GBuffer may be tile-local.
	Caps.bSurfaceNormalSampleable = Caps.bMobileRenderer
		? (Caps.bMobileDeferredShading && !MobileAllowFramebufferFetch(Platform))
		: !IsForwardShadingEnabled(Platform);
	return Caps;
}

void FShaderPlatformCaps::AppendKey(FShaderKeyGenerator& KeyGen) const
{
	// Append new fields at the end.
	uint32 Bits = 0;
	uint32 BitIndex = 0;
	auto AddBit = [&Bits, &BitIndex](bool bValue)
	{
		Bits |= (bValue ? 1u : 0u) << BitIndex;
		++BitIndex;
	};

	AddBit(bMobileRenderer);
	AddBit(bMobileDeferredShading);
	AddBit(bMobileGBufferCustomData);
	AddBit(bTileLocalAccess);
	AddBit(bSurfaceNormalSampleable);
	check(BitIndex <= 32);

	KeyGen.AppendSeparator();
	KeyGen.AppendDebugText(TEXT("Caps"));
	KeyGen.AppendHex(Bits);
}

TArray<FShaderPlatformCaps::FDefine, TInlineAllocator<4>> FShaderPlatformCaps::GetDefines() const
{
	return {
		{ TEXT("PLATFORM_CAPS_SURFACE_NORMAL_SAMPLEABLE"), bSurfaceNormalSampleable },
		// The mobile renderer's interpolator budget.
		{ TEXT("PLATFORM_CAPS_REDUCED_INTERPOLATORS"), bMobileRenderer },
		// Scene texture GBuffer layout; GBUFFER_REPRESENTATION (DeferredShadingCommon.ush) refines it with the Substrate adaptive GBuffer.
		{ TEXT("SURFACE_GBUFFER_LAYOUT_DESKTOP"), !bMobileRenderer },
		{ TEXT("SURFACE_GBUFFER_LAYOUT_MOBILE"), bMobileRenderer },
	};
}

void FShaderPlatformCaps::SetDefines(FShaderCompilerEnvironment& Environment) const
{
	// Shaders compiled without this environment use the fallbacks in Platform.ush.
	for (const FDefine& Define : GetDefines())
	{
		Environment.SetDefine(Define.Name, Define.bValue ? 1 : 0);
	}
}
