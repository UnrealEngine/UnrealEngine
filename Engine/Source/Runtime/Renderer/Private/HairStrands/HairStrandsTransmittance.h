// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	HairStrandsTransmittance.h: Hair strands transmittance evaluation.
=============================================================================*/

#pragma once

#include "CoreMinimal.h"
#include "HairStrandsVolumetricScattering.h"
#include "RendererInterface.h"
#include "RenderGraphResources.h"
#include "ScenePrivateBase.h"

class FLightSceneInfo;
class FViewInfo;
class FVirtualShadowMapArray;
class FVisibleLightInfo;

struct FHairStrandsTransmittanceMaskData
{
	// With the volumetric multiple scattering, each element carries a second word holding the in-scattered radiance.
	// Producers which do not traverse the voxel structure leave it zeroed, which makes the lighting fall back to dual
	// scattering. Kept in sync with FPackedHairTransmittanceMask in HairStrandsDeepTransmittanceCommon.ush.
	static constexpr EPixelFormat Format = IsHairStrandsVolumetricMultipleScatteringEnabled() ? PF_R32G32_UINT : PF_R32_UINT;
	static constexpr uint32 ElementSizeInBytes = IsHairStrandsVolumetricMultipleScatteringEnabled() ? 2 * sizeof(uint32) : sizeof(uint32);

	FRDGBufferRef TransmittanceMask = nullptr;
};

/// Write opaque hair shadow onto screen shadow mask to have fine hair details cast onto opaque geometries
void RenderHairStrandsShadowMask(
	FRDGBuilder& GraphBuilder,
	const TArray<FViewInfo>& Views,
	const FLightSceneInfo* LightSceneInfo,
	const FVisibleLightInfoArray& VisibleLightInfos,
	const bool bProjectingForForwardShading,
	FRDGTextureRef ScreenShadowMaskTexture); 

/// Write opaque hair shadow onto screen shadow mask to have fine hair details cast onto opaque geometries (deep shadow caster only)
void RenderHairStrandsDeepShadowMask(
	FRDGBuilder& GraphBuilder,
	const TArray<FViewInfo>& Views,
	const FLightSceneInfo* LightSceneInfo,
	const FVisibleLightInfoArray& VisibleLightInfos,
	FRDGTextureRef OutShadowMask);

/// Output hair transmittance per hair sample for a given light
FHairStrandsTransmittanceMaskData RenderHairStrandsTransmittanceMask(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View, int32 ViewIndex,
	const class FLightSceneInfo* LightSceneInfo,
	const bool bProjectingForForwardShading,
	FRDGTextureRef ScreenShadowMaskSubPixelTexture);

/// Output hair transmittance per hair sample for all lights using the forward cluster lights
FHairStrandsTransmittanceMaskData RenderHairStrandsOnePassTransmittanceMask(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View, int32 ViewIndex,
	FRDGTextureRef ShadowMaskBits,
	FVirtualShadowMapArray& VirtualShadowMapArray);