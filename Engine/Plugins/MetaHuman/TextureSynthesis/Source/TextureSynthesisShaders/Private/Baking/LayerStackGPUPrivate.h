// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/LayerStackGPU.h"

/**
 * Module-internal parts of the layer stack: the default kernels and the pass builders after the filter, in its order (per
 * visible layer its mask chain and its blend, then the finish pass); not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/** Loads CurvatureGenerator of the default resource source (GetDefaultResourceSource) once per process. */
TSharedPtr<const FCurvatureGeneratorKernels> GetDefaultCurvatureGeneratorKernels(FString& OutError);

/**
 * The blur kernel for a mask reduced by Divisor along each axis: each tap of Kernel is spread over the reduced taps with
 * the tent weights of linear interpolation, so the sum of the taps stays the same. Divisor 1 returns the kernel.
 */
void ResampleBlurKernel(const TArray<float>& Kernel, FIntPoint KernelSize, int32 Divisor, TArray<float>& OutKernel, FIntPoint& OutKernelSize);

/**
 * The mask operations of one layer, bottom to top; returns the mask before the opacity, one float per texel. Reads the AO,
 * the curvature, kernels, stroke maps and bitmaps; it never reads the albedo or the composite.
 */
FRDGBufferRef AddLayerMaskPasses(FRDGBuilder& GraphBuilder, const FLightingBakeRDGInputs& Inputs, const FLayerStackSettings& Settings, const FPainterLayer& Layer,
	const FLayerMaskChainOptions& Options);

/** One layer blend in linear light with weight opacity times mask. DisplayColor is the layer's sRGB display color; the pass receives its exact linear value. */
FRDGBufferRef AddLayerBlendPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FRDGBufferRef Composite, FRDGBufferRef Mask, const FString& LayerName,
	const FVector3f& DisplayColor, float Opacity, EPainterBlend Blend);

/** Display values of the composite; empty texels keep their albedo. One float4 per texel, w = 1 for a lit texel. */
FRDGBufferRef AddLayerStackFinishPass(FRDGBuilder& GraphBuilder, FIntPoint Size, FRDGBufferRef Composite);
}
