// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/StaticArray.h"
#include "Math/NumericLimits.h"
#include "RendererInterface.h"
#include "Templates/RefCounting.h"

class FRHITexture;

/**
 * nDisplay bloom: the map of light around the ViewPoint and its blurred copies, kept from view to view and frame to
 * frame. Its owner (one per viewport manager) passes it to every view's bloom pass. Render thread only.
 */
struct FDisplayClusterShadersBloomState
{
	/** Bloom1 to Bloom6 */
	static constexpr int32 NumBloomStages = 6;

	/** The map with its mips */
	TRefCountPtr<IPooledRenderTarget> Map;

	/** The map blurred for each bloom stage read from it */
	TStaticArray<TRefCountPtr<IPooledRenderTarget>, NumBloomStages> Blurs;

	/** FSceneViewFamily::FrameCounter of the frame the blurs were made in */
	uint64 FrameCounter = TNumericLimits<uint64>::Max();

	/** Kernel angle of each bloom stage the blurs were made with */
	TStaticArray<float, NumBloomStages> StageAngles = TStaticArray<float, NumBloomStages>(InPlace, 0.f);

	/** Bloom stages blurred from the map */
	uint32 MapStageMask = 0;

	/** Bloom threshold the map was copied with */
	float BloomThreshold = -1.f;

	/** Last exposure of the view whose threshold the map was copied with; 0 without a threshold */
	float ThresholdExposure = 0.f;
};

/**
 * nDisplay bloom for one view (IDisplayClusterShaders::AddBloomPass_RenderThread).
 *
 * Bloom stages narrower than two map texels blur the view's own image with a kernel shaped by the view's projection.
 * The wider stages read one map of the light around the ViewPoint that every view shares, so a direction gets the same
 * glow in every view that shows it.
 */
struct FDisplayClusterShaderParameters_Bloom
{
	/** State shared by every view of the ViewPoint; must not be null */
	FDisplayClusterShadersBloomState* State = nullptr;

	/** Map of the light around the ViewPoint: a cube of scene color without pre-exposure; must not be null */
	FRHITexture* MapCube = nullptr;

	/**
	 * Horizontal scale (projection M00) of the ViewPoint's frame. Bloom sizes are fractions of that frame's width, so
	 * every view of the ViewPoint blurs by the same angles.
	 */
	float LensProjectionM00 = 1.f;
};
