// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/AOBakeGPU.h"
#include "Baking/GraphSteps.h"
#include "Baking/HeadBakeSettings.h"
#include "Baking/LayerStackGPU.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/SecureHash.h"
#include "RenderGraphFwd.h"
#include "RenderGraphResources.h"
#include "Templates/SharedPointer.h"

#define UE_API TEXTURESYNTHESISSHADERS_API

/**
 * Everything of the lighting that does not depend on the albedo, computed once per head mesh and kept on the GPU.
 *
 * Painter's lighting stack in this plugin is a filter (Baked Lighting Stylized with Replace) followed by fill layers. The
 * filter output is min(Base * L, 1) with a light term L that depends only on the normal, the AO and the filter knobs. Each
 * layer mask depends only on the AO, the curvature value, the preset's kernels, stroke maps and bitmaps. So one bake per
 * mesh produces the AO, the normals, the curvature, every layer mask and L, and a texture request needs only the albedo
 * chain and the compose (AddHeadLightingComposePasses).
 */
namespace UE::TextureSynthesis::Baking
{
struct FHeadLightingCacheOptions
{
	/** Runs each step group in its own render graph with its own wait, so that each step has its own time. */
	bool bPerStepDiagnostics = false;
	/** Enters the settings hash, for example the SHA-256 of the preset file; the large preset arrays are not hashed. */
	FString PresetIdentity;
	/**
	 * The GPU copies of the preset's stroke and bitmap images, kept across bakes (FLayerStackGPUImages). Null uploads them
	 * in each bake. The result is the same in every bit.
	 */
	TSharedPtr<FLayerStackGPUImages> PresetImages;
};

/** One visible layer of the preset with its cached mask and the values its blend pass needs. */
struct FHeadLightingCachedLayer
{
	FString Name;
	TRefCountPtr<FRDGPooledBuffer> Mask;
	FVector3f DisplayColor = FVector3f(1.0f);
	float Opacity = 1.0f;
	EPainterBlend Blend = EPainterBlend::Normal;
};

/**
 * The per-mesh cache. Immutable after the bake; share it as TSharedPtr<const FHeadLightingCache>. Its GPU buffers are
 * released on the render thread when the last reference goes.
 */
class FHeadLightingCache
{
public:
	FHeadLightingCache() = default;
	UE_API ~FHeadLightingCache();
	FHeadLightingCache(const FHeadLightingCache&) = delete;
	FHeadLightingCache& operator=(const FHeadLightingCache&) = delete;

	/** Atlas size of every cached map, and of the request's composite. */
	FIntPoint Size = FIntPoint::ZeroValue;

	/** GPU buffers, one value per texel. AO: float. Normals: float4 with the unit normal in xyz. TexelInfo: uint. */
	TRefCountPtr<FRDGPooledBuffer> AO;
	TRefCountPtr<FRDGPooledBuffer> Normals;
	TRefCountPtr<FRDGPooledBuffer> TexelInfo;
	/**
	 * Raw curvature at the size of the curvature pass (ResolvedCurvaturePass) and stored curvature value at the atlas
	 * size, float; null when the preset needs no curvature.
	 */
	TRefCountPtr<FRDGPooledBuffer> Curvature;
	TRefCountPtr<FRDGPooledBuffer> CurvatureValue;
	/** The light term L of the filter: float4, xyz = pow(max(light, 0), 1 / 2.2), w = 1 for a lit texel. */
	TRefCountPtr<FRDGPooledBuffer> LightTerm;
	/** The visible layers in layer order. */
	TArray<FHeadLightingCachedLayer> Layers;
	/** The filter's Replace opacity and visibility. */
	float FilterOpacity = 1.0f;
	bool bFilterVisible = true;

	/** The bake settings, their resolution for the two bakes, the size measures and the guard result. */
	FHeadBakeSettings BakeSettings;
	FAOBakeSettings ResolvedAO;
	/**
	 * The settings of the AO pass. They equal ResolvedAO, the settings of the normals pass at the atlas size, unless the
	 * bake settings ask for a separate AO bake (FHeadBakeSettings::HasSeparateAOBake): then the size is the atlas size
	 * divided by AOResolutionDivisor and the sample count is the AO sample count.
	 */
	FAOBakeSettings ResolvedAOPass;
	FCurvatureBakeSettings ResolvedCurvature;
	/**
	 * The settings of the curvature pass. They equal ResolvedCurvature unless the bake settings ask for a separate
	 * curvature bake (FHeadBakeSettings::HasSeparateCurvatureBake): then the size is the atlas size divided by
	 * CurvatureResolutionDivisor and the sample count is the curvature sample count. The stored value of a reduced
	 * pass is enlarged to the atlas size.
	 */
	FCurvatureBakeSettings ResolvedCurvaturePass;
	FHeadSizeMeasures SizeMeasures;
	/** SHA-1 of the bake settings, the atlas size, the preset's scalar knobs and FHeadLightingCacheOptions::PresetIdentity. */
	FSHAHash SettingsHash;

	/** Statistics of the bakes. */
	FVector2f CurvatureRawRange = FVector2f::ZeroVector;
	int32 BVHNodes = 0;
	int32 BVHDepth = 0;
	int32 GridEntries = 0;
	/** Sum of the sizes of the cached GPU buffers in bytes. */
	int64 GPUBytes = 0;
	FString RHIName;
	FString AdapterName;
	/** The steps of the bake in order, and the wall-clock time of the whole call. */
	TArray<FGPUStepTiming> Steps;
	double TotalSeconds = 0.0;
	bool bPerStepDiagnostics = false;

	bool UsesCurvature() const
	{
		return CurvatureValue.IsValid();
	}
	FString GetSettingsHashString() const
	{
		return SettingsHash.ToString();
	}
};

/**
 * Bakes the per-mesh cache of a head for one lighting preset and one atlas size. Call from any thread: the render graphs
 * run through RunBlockingGraph, which blocks the calling thread until the GPU work and the readbacks are done (on the
 * game thread it also blocks rendering; on a task the render thread waits only in bounded slices, within
 * TextureSynthesis.WorkerReadbackTimeoutSeconds).
 *
 * Steps: one mesh preparation on the CPU and one upload for both bakes; the AO and normal bake; the curvature bake when a
 * visible layer uses the curvature generator, with the stored value computed on the CPU (ToneMapCurvature), and
 * enlarged to the atlas size when the curvature pass is smaller; then the mask chain of every visible layer and the
 * light term. The size guard of BakeSettings runs first: a failing head returns
 * false with the guard message, a warning is kept in SizeMeasures.
 *
 * Mesh: triangle soup, three positions, normals and UVs per triangle, mesh-local centimeters, UV row y increasing with V.
 * Preset: settings that pass Preset.Validate(AtlasSize); the preset is not referenced after the call.
 */
UE_API bool BakeHeadLightingCache(const FAOBakeMesh& Mesh, const FHeadBakeSettings& BakeSettings, const FLayerStackSettings& Preset, FIntPoint AtlasSize,
	const FHeadLightingCacheOptions& Options, TSharedPtr<const FHeadLightingCache>& OutCache, FString& OutError);
}

#undef UE_API
