// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

// Core
#include "Math/Vector.h"
#include "Math/Vector4.h"

// RenderCore
#include "RenderGraphFwd.h"

// RHI
#include "PixelFormat.h"

class FRHITexture;

#define UE_API CHARACTEREDITTOOLSSHADERS_API

/**
 * RDG pass helpers of the tattoo builder stamps: projected stamp rasters into the P/W/M accumulators of
 * CharacterTattooBuilderPasses.h, the weighted merge of a contribution, and the scaled resolve.
 *
 * Projector space: for a reference position P and unit normal N,
 *   u = 0.5 + dot(P - C, Right) / Width, v = 0.5 - dot(P - C, Up) / Height, depth = dot(P - C, Normal) / Depth, facing = dot(N, Normal).
 * Depth grows towards the projector. Every value is linear over a triangle, so the GPU interpolates them like the CPU-clipped
 * patch corners.
 */
namespace UE::CharacterEditTools::Shaders
{
	/** Projector depth-map format (depth buffer, sampled as SRV): stores (depth + 1) / 2, the maximum = nearest the projector. */
	inline constexpr EPixelFormat TattooStampDepthFormat = PF_DepthStencil;

	/** Facing feather of a stamp: alpha *= smoothstep(MinFacing, MinFacing + FacingFeather, facing). */
	inline constexpr float TattooStampFacingFeather = 0.2f;

	struct FTattooStampPassParams
	{
		/** Linear-sampled artwork SRV (sRGB decoded by the view). Must be valid. */
		FRHITexture* Artwork = nullptr;
		float Opacity = 1.0f;
		float MinFacing = 0.25f;
	};

	/** Reference space -> projector space: x = dot(float4(P, 1), U) etc., facing = dot(N, Normal). */
	struct FTattooStampProjectorTransform
	{
		FVector4f U = FVector4f(0.0f, 0.0f, 0.0f, 0.5f);
		FVector4f V = FVector4f(0.0f, 0.0f, 0.0f, 0.5f);
		FVector4f Depth = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
		FVector3f Normal = FVector3f(0.0f, 0.0f, 1.0f);
	};

	/** True if the stamp shaders are compiled and usable (same conditions as IsTattooBuilderShadersAvailable). */
	UE_API bool IsTattooStampShadersAvailable();

	/**
	 * "CPU" mode: rasterises the CPU patch at its target UVs (PatchVertices: 2 float4 per corner, (u, v, depth, facing) then
	 * (target uv, 0, 0); 3 corners per triangle). The PS samples Artwork at the projector UV:
	 * a = saturate(src.a * Opacity) * smoothstep(MinFacing, MinFacing + 0.2, facing), then blends into Accum
	 * (rgb: src * a + dst * (1 - a); w: a + w * (1 - a)) and Max (max(M, a)) with fixed-function blending (no UAV races).
	 */
	UE_API void AddTattooStampPatchPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InPatchVertices, int32 InNumTriangles,
		const FTattooStampPassParams& InParams, FRDGTextureRef InAccum, FRDGTextureRef InMax);

	/**
	 * "GPU" mode, 1/2: orthographic projector depth of the occluder triangles (OccluderPositions: float4 (reference xyz, 1),
	 * 3 per triangle) into a DepthResolution^2 map, keeping the nearest. Each texel is pushed back by half its depth slope
	 * (the receiver test samples the texel nearest to it, so a receiver never occludes itself on slopes).
	 */
	UE_API FRDGTextureRef AddTattooStampDepthPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InOccluderPositions, int32 InNumTriangles,
		const FTattooStampProjectorTransform& InProjector, int32 InDepthResolution);

	/**
	 * "GPU" mode, 2/2: rasterises the listed surface triangles at UV0. SurfaceVertices: 2 float4 per vertex (reference
	 * position.xyz, uv0.x), (unit normal.xyz, uv0.y); SurfaceIndices: 3 uint per surface triangle; TriangleList: NumTriangles
	 * surface triangle indices (the connected triangles). Per pixel: projector coordinates, clip u, v in [0, 1], depth in [-1, 1],
	 * facing in [MinFacing, 1.000001], visible when depth >= DepthMap(u, v) - Bias; then the blend of the patch pass.
	 */
	UE_API void AddTattooStampProjectorPass(FRDGBuilder& GraphBuilder, FRDGBufferRef InSurfaceVertices, FRDGBufferRef InSurfaceIndices,
		FRDGBufferRef InTriangleList, int32 InNumTriangles, FRDGTextureRef InDepthMap, const FTattooStampProjectorTransform& InProjector, float InBias,
		const FTattooStampPassParams& InParams, FRDGTextureRef InAccum, FRDGTextureRef InMax);

	/**
	 * Weighted merge, in place on Accum/Max: Accum.rgb = C.rgb + Prev.rgb * (1 - saturate(Wc)), W = Wc + Wp * (1 - saturate(Wc)),
	 * M = max(Mc, Mp).
	 */
	UE_API void AddTattooMergePass(FRDGBuilder& GraphBuilder, FRDGTextureRef InContributionAccum, FRDGTextureRef InContributionMax,
		FRDGTextureRef InAccum, FRDGTextureRef InMax);

	/**
	 * Resolve into targets of any size: Color/Alpha at TargetExtent from P/W/M sampled bilinearly (clamped) at
	 * (Pixel + 0.5) / TargetExtent. Equal sizes give exactly AddTattooResolvePass. Color and Alpha must have the same size.
	 * bInColorSRGB: as AddTattooResolvePass.
	 */
	UE_API void AddTattooResolveScaledPass(FRDGBuilder& GraphBuilder, FRDGTextureRef InAccum, FRDGTextureRef InMax, FRDGTextureRef InColor, FRDGTextureRef InAlpha,
		bool bInColorSRGB = false);
}

#undef UE_API
