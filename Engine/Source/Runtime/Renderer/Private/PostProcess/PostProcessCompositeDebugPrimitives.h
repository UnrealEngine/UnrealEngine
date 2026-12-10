// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once
#include "PostProcess/PostProcessCompositePrimitivesCommon.h"

class FElementDrawer;
class FVirtualShadowMapArray;

#if UE_ENABLE_DEBUG_DRAWING
struct FDebugPrimitiveInputs
{
	// [Required] The scene color the overlay is composited onto.
	FScreenPassTexture SceneColor;

	// [Required] The scene depth debug primitives are depth tested against.
	FScreenPassTexture SceneDepth;

	// [Required] Scene depth temporally upsampled for stable depth testing, or SceneDepth, and its jitter. See TemporalUpscaleDepthPass.
	FScreenPassTexture StableSceneDepth;
	FVector2f StableSceneDepthJitter = FVector2f::ZeroVector;

	// [Optional] Lens distortion applied on the scene color.
	FLensDistortionLUT LensDistortionLUT;

	// [Optional] Used for virtual shadow map visualization.
	FVirtualShadowMapArray* VirtualShadowMapArray = nullptr;

	// [Optional] Decode Metal MSAA HDR encoded scene color.
	bool bUseMetalMSAAHDRDecode = false;

	// [Optional] Element drawers whose batched elements are drawn like the view's debug primitives. Their meshes are not drawn.
	TArray<const FElementDrawer*, TInlineAllocator<1>> ElementDrawers;
};

void AddDebugPrimitivePass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	int32 ViewIndex,
	FSceneUniformBuffer& SceneUniformBuffer,
	const FDebugPrimitiveInputs& Inputs,
	FAuthoringOverlay& Overlay);
#endif

bool IsDebugPrimitivePassEnabled(const FViewInfo& View);
