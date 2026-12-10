// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	LumenViewState.h:
=============================================================================*/

#pragma once

#include "RenderGraphResources.h"
#include "SceneTexturesConfig.h"
#include "SceneRendering.h"

const static int32 NumLumenDiffuseIndirectTextures = 2;
// Must match shader
const static int32 MaxVoxelClipmapLevels = 8;

class FLumenGatherCvarState
{
public:

	FLumenGatherCvarState();

	int32 TraceMeshSDFs;
	float MeshSDFTraceDistance;
	float SurfaceBias;
	int32 VoxelTracingMode;
	int32 DirectLighting;

	inline bool operator==(const FLumenGatherCvarState& Rhs) const
	{
		return TraceMeshSDFs == Rhs.TraceMeshSDFs &&
			MeshSDFTraceDistance == Rhs.MeshSDFTraceDistance &&
			SurfaceBias == Rhs.SurfaceBias &&
			VoxelTracingMode == Rhs.VoxelTracingMode &&
			DirectLighting == Rhs.DirectLighting;
	}
};

class FScreenProbeGatherTemporalState
{
public:
	TRefCountPtr<IPooledRenderTarget> DiffuseIndirectHistoryRT;
	TRefCountPtr<IPooledRenderTarget> BackfaceDiffuseIndirectHistoryRT;
	TRefCountPtr<IPooledRenderTarget> RoughSpecularIndirectHistoryRT; 
	TRefCountPtr<IPooledRenderTarget> FastUpdateMode_NumFramesAccumulatedHistoryRT;
	TRefCountPtr<IPooledRenderTarget> ShortRangeAOHistoryRT;
	TRefCountPtr<IPooledRenderTarget> ShortRangeGIHistoryRT;
	FIntRect ProbeHistoryViewRect;
	FVector4f ProbeHistoryScreenPositionScaleBias;
	TRefCountPtr<IPooledRenderTarget> HistoryScreenProbeSceneDepth;
	TRefCountPtr<IPooledRenderTarget> HistoryScreenProbeTranslatedWorldPosition;
	TRefCountPtr<IPooledRenderTarget> ProbeHistoryScreenProbeRadiance;
	TRefCountPtr<IPooledRenderTarget> ImportanceSamplingHistoryScreenProbeRadiance;
	FLumenGatherCvarState LumenGatherCvars;
	FIntPoint HistoryEffectiveResolution;
	uint32 HistorySubstrateMaxClosureCount;

	FScreenProbeGatherTemporalState()
	{
		ProbeHistoryViewRect = FIntRect(0, 0, 0, 0);
		ProbeHistoryScreenPositionScaleBias = FVector4f(1, 1, 0, 0);
		HistoryEffectiveResolution = FIntPoint(0,0);
		HistorySubstrateMaxClosureCount = 0;
	}

	void SafeRelease()
	{
		DiffuseIndirectHistoryRT.SafeRelease();
		BackfaceDiffuseIndirectHistoryRT.SafeRelease();
		RoughSpecularIndirectHistoryRT.SafeRelease();
		FastUpdateMode_NumFramesAccumulatedHistoryRT.SafeRelease();
		ShortRangeAOHistoryRT.SafeRelease();
		ShortRangeGIHistoryRT.SafeRelease();
		HistoryScreenProbeSceneDepth.SafeRelease();
		HistoryScreenProbeTranslatedWorldPosition.SafeRelease();
		ProbeHistoryScreenProbeRadiance.SafeRelease();
		ImportanceSamplingHistoryScreenProbeRadiance.SafeRelease();
	}

#if WITH_MGPU
	void GatherCrossGPUTransferTextures(TArray<TRefCountPtr<IPooledRenderTarget>, SceneRenderingAllocator>& OutTextures) const
	{
		auto AddTexture = [&OutTextures](const TRefCountPtr<IPooledRenderTarget>& Target)
		{
			if (Target)
			{
				OutTextures.Add(Target);
			}
		};

		AddTexture(DiffuseIndirectHistoryRT);
		AddTexture(RoughSpecularIndirectHistoryRT);
		AddTexture(FastUpdateMode_NumFramesAccumulatedHistoryRT);
		AddTexture(ShortRangeAOHistoryRT);
		AddTexture(ShortRangeGIHistoryRT);
		AddTexture(HistoryScreenProbeSceneDepth);
		AddTexture(HistoryScreenProbeTranslatedWorldPosition);
		AddTexture(ProbeHistoryScreenProbeRadiance);
		AddTexture(ImportanceSamplingHistoryScreenProbeRadiance);
	}
#endif  // WITH_MGPU

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

class FReSTIRTemporalResamplingState
{
public:

	FIntRect HistoryViewRect;
	FVector4f HistoryScreenPositionScaleBias;
	FIntPoint HistoryReservoirViewSize;
	FIntPoint HistoryReservoirBufferSize;
	TRefCountPtr<IPooledRenderTarget> TemporalReservoirRayDirectionRT;
	TRefCountPtr<IPooledRenderTarget> TemporalReservoirTraceRadianceRT;
	TRefCountPtr<IPooledRenderTarget> TemporalReservoirTraceHitDistanceRT;
	TRefCountPtr<IPooledRenderTarget> TemporalReservoirTraceHitNormalRT;
	TRefCountPtr<IPooledRenderTarget> TemporalReservoirWeightsRT;
	TRefCountPtr<IPooledRenderTarget> DownsampledDepthHistoryRT;
	TRefCountPtr<IPooledRenderTarget> DownsampledNormalHistoryRT;

	FReSTIRTemporalResamplingState()
	{
		HistoryViewRect = FIntRect(0, 0, 0, 0);
		HistoryScreenPositionScaleBias = FVector4f(1, 1, 0, 0);
		HistoryReservoirViewSize = FIntPoint(0, 0);
		HistoryReservoirBufferSize = FIntPoint(0, 0);
	}

	void SafeRelease()
	{
		TemporalReservoirRayDirectionRT.SafeRelease();
		TemporalReservoirTraceRadianceRT.SafeRelease();
		TemporalReservoirTraceHitDistanceRT.SafeRelease();
		TemporalReservoirTraceHitNormalRT.SafeRelease();
		TemporalReservoirWeightsRT.SafeRelease();
		DownsampledDepthHistoryRT.SafeRelease();
		DownsampledNormalHistoryRT.SafeRelease();
	}
};

class FReSTIRTemporalAccumulationState
{
public:
	FIntRect DiffuseIndirectHistoryViewRect;
	FVector4f DiffuseIndirectHistoryScreenPositionScaleBias;
	TRefCountPtr<IPooledRenderTarget> DiffuseIndirectHistoryRT;
	TRefCountPtr<IPooledRenderTarget> RoughSpecularIndirectHistoryRT;
	TRefCountPtr<IPooledRenderTarget> ResolveVarianceHistoryRT;
	TRefCountPtr<IPooledRenderTarget> NumFramesAccumulatedRT;
	FIntPoint HistorySceneTexturesExtent;
	FIntPoint HistoryEffectiveResolution;

	FReSTIRTemporalAccumulationState()
	{
		DiffuseIndirectHistoryViewRect = FIntRect(0, 0, 0, 0);
		DiffuseIndirectHistoryScreenPositionScaleBias = FVector4f(1, 1, 0, 0);
	}

	void SafeRelease()
	{
		DiffuseIndirectHistoryRT.SafeRelease();
		RoughSpecularIndirectHistoryRT.SafeRelease();
		ResolveVarianceHistoryRT.SafeRelease();
		NumFramesAccumulatedRT.SafeRelease();
	}
};

class FReSTIRGatherTemporalState
{
public:

	FReSTIRTemporalResamplingState TemporalResamplingState;
	FReSTIRTemporalAccumulationState TemporalAccumulationState;

	void SafeRelease()
	{
		TemporalResamplingState.SafeRelease();
		TemporalAccumulationState.SafeRelease();
	}
};

class FReflectionTemporalState
{
public:
	TRefCountPtr<IPooledRenderTarget> SpecularAndSecondMomentHistory;
	TRefCountPtr<IPooledRenderTarget> NumFramesAccumulatedHistory;

	TRefCountPtr<IPooledRenderTarget> DepthWithTranslucencyHistory;

	uint32 HistoryFrameIndex = 0;
	FIntRect HistoryViewRect = FIntRect(0, 0, 0, 0);
	FVector4f HistoryScreenPositionScaleBias = FVector4f(1.0f, 1.0f, 0.0f, 0.0f);
	FVector4f HistoryUVMinMax = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f HistoryGatherUVMinMax = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);
	FVector4f HistoryBufferSizeAndInvSize = FVector4f(0.0f, 0.0f, 0.0f, 0.0f);

	void SafeRelease()
	{
		SpecularAndSecondMomentHistory.SafeRelease();
		NumFramesAccumulatedHistory.SafeRelease();
		DepthWithTranslucencyHistory.SafeRelease();
	}

#if WITH_MGPU
	void GatherCrossGPUTransferTextures(TArray<TRefCountPtr<IPooledRenderTarget>, SceneRenderingAllocator>& OutTextures) const
	{
		auto AddTexture = [&OutTextures](const TRefCountPtr<IPooledRenderTarget>& Target)
		{
			if (Target)
			{
				OutTextures.Add(Target);
			}
		};

		AddTexture(SpecularAndSecondMomentHistory);
		AddTexture(NumFramesAccumulatedHistory);
		AddTexture(DepthWithTranslucencyHistory);
	}
#endif  // WITH_MGPU

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

class FRadianceCacheClipmap
{
public:
	/** World space bounds. */
	FVector Center;
	float Extent;

	FVector3d CornerWorldSpace;
	FVector3f CornerTranslatedWorldSpace;

	float ProbeTMin;

	/** Offset applied to UVs so that only new or dirty areas of the volume texture have to be updated. */
	FVector VolumeUVOffset;

	/* Distance between two probes. */
	float CellSize;
};

class FRadianceCacheState
{
public:
	FRadianceCacheState()
	{}

	TArray<FRadianceCacheClipmap> Clipmaps;

	float ClipmapWorldExtent = 0.0f;
	float ClipmapDistributionBase = 0.0f;
	float CachedLightingPreExposure = 0.0f;
	int32 ProbeOffsetMode = 0;

	/** Clipmaps of probe indexes, used to lookup the probe index for a world space position. */
	TRefCountPtr<IPooledRenderTarget> RadianceProbeIndirectionTexture;

	TRefCountPtr<IPooledRenderTarget> RadianceProbeAtlasTexture;
	TRefCountPtr<IPooledRenderTarget> SkyVisibilityProbeAtlasTexture;
	/** Texture containing radiance cache probes, ready for sampling with bilinear border. */
	TRefCountPtr<IPooledRenderTarget> FinalRadianceAtlas;
	TRefCountPtr<IPooledRenderTarget> FinalSkyVisibilityAtlas;
	TRefCountPtr<IPooledRenderTarget> FinalIrradianceAtlas;
	TRefCountPtr<IPooledRenderTarget> ProbeOcclusionAtlas;

	TRefCountPtr<IPooledRenderTarget> DepthProbeAtlasTexture;

	TRefCountPtr<FRDGPooledBuffer> ProbeAllocator;
	TRefCountPtr<FRDGPooledBuffer> ProbeFreeListAllocator;
	TRefCountPtr<FRDGPooledBuffer> ProbeFreeList;
	TRefCountPtr<FRDGPooledBuffer> ProbeLastUsedFrame;
	TRefCountPtr<FRDGPooledBuffer> ProbeLastTracedFrame;
	TRefCountPtr<FRDGPooledBuffer> ProbeWorldOffset;
	EPixelFormat ProbeWorldOffsetFormat = PF_R8;

	TRefCountPtr<FRDGPooledBuffer> ProbeInterpolationMisses;
	TRefCountPtr<FRDGPooledBuffer> ProbeAdaptiveIndices;
	TRefCountPtr<FRDGPooledBuffer> ProbeValid;
	TRefCountPtr<FRDGPooledBuffer> AllocatedProbeData;
	TRefCountPtr<FRDGPooledBuffer> DispatchAllocatedProbesIndirectArgs;

	void ReleaseTextures()
	{
		RadianceProbeIndirectionTexture.SafeRelease();
		RadianceProbeAtlasTexture.SafeRelease();
		SkyVisibilityProbeAtlasTexture.SafeRelease();
		FinalRadianceAtlas.SafeRelease();
		FinalSkyVisibilityAtlas.SafeRelease();
		FinalIrradianceAtlas.SafeRelease();
		ProbeOcclusionAtlas.SafeRelease();
		DepthProbeAtlasTexture.SafeRelease();
		ProbeAllocator.SafeRelease();
		ProbeFreeListAllocator.SafeRelease();
		ProbeFreeList.SafeRelease();
		ProbeLastUsedFrame.SafeRelease();
		ProbeLastTracedFrame.SafeRelease();
		ProbeWorldOffset.SafeRelease();
		ProbeInterpolationMisses.SafeRelease();
		ProbeAdaptiveIndices.SafeRelease();
		ProbeValid.SafeRelease();
		AllocatedProbeData.SafeRelease();
		DispatchAllocatedProbesIndirectArgs.SafeRelease();
	}

#if WITH_MGPU
	void GatherCrossGPUTransferResources(TArray<TRefCountPtr<IPooledRenderTarget>, SceneRenderingAllocator>& OutTextures, TArray<TRefCountPtr<FRDGPooledBuffer>, SceneRenderingAllocator>& OutBuffers) const
	{
		auto AddTexture = [&OutTextures](const TRefCountPtr<IPooledRenderTarget>& Target)
		{
			if (Target)
			{
				OutTextures.Add(Target);
			}
		};

		auto AddBuffer = [&OutBuffers](const TRefCountPtr<FRDGPooledBuffer>& Buffer)
		{
			if (Buffer)
			{
				OutBuffers.Add(Buffer);
			}
		};

		AddTexture(RadianceProbeIndirectionTexture);
		AddTexture(RadianceProbeAtlasTexture);
		AddTexture(SkyVisibilityProbeAtlasTexture);
		AddTexture(FinalRadianceAtlas);
		AddTexture(FinalIrradianceAtlas);
		AddTexture(ProbeOcclusionAtlas);
		AddTexture(DepthProbeAtlasTexture);

		AddBuffer(ProbeAllocator);
		AddBuffer(ProbeFreeListAllocator);
		AddBuffer(ProbeFreeList);
		AddBuffer(ProbeLastUsedFrame);
		AddBuffer(ProbeLastTracedFrame);
		AddBuffer(ProbeWorldOffset);
		AddBuffer(ProbeInterpolationMisses);
		AddBuffer(ProbeAdaptiveIndices);
		AddBuffer(ProbeValid);
		AddBuffer(AllocatedProbeData);
		AddBuffer(DispatchAllocatedProbesIndirectArgs);
	}
#endif  // WITH_MGPU

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

class FLumenWorldCacheState
{
public:
	TRefCountPtr<FRDGPooledBuffer> HashTable;
	TRefCountPtr<FRDGPooledBuffer> EntryState;
	TRefCountPtr<FRDGPooledBuffer> Lighting;
	TRefCountPtr<FRDGPooledBuffer> Accumulation;
	TRefCountPtr<FRDGPooledBuffer> IndirectLighting;
	TRefCountPtr<FRDGPooledBuffer> IndirectAccumulation;
	TRefCountPtr<FRDGPooledBuffer> EntryInfo;
	TRefCountPtr<FRDGPooledBuffer> FreeList;
	TRefCountPtr<FRDGPooledBuffer> Allocator;

	uint32 MaxEntries = 0;
	uint32 MaxDataEntries = 0;
	EPixelFormat LightingFormat = PF_Unknown;
	float FirstClipmapRadius = 0.0f;
	uint32 ClipmapResolution = 0;
	FVector CacheOrigin = FVector::ZeroVector;

	void SafeRelease();
	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

class FLumenViewState
{
public:

	FScreenProbeGatherTemporalState ScreenProbeGatherState;
	FReSTIRGatherTemporalState ReSTIRGatherState;
	FReflectionTemporalState ReflectionState;
	FReflectionTemporalState TranslucentReflectionState;
	FReflectionTemporalState WaterReflectionState;

	// Translucency
	FIntVector PrevTranslucencyGridSize = FIntVector::ZeroValue;

	TRefCountPtr<IPooledRenderTarget> TranslucencyVolume0;
	TRefCountPtr<IPooledRenderTarget> TranslucencyVolume1;

	FRadianceCacheState RadianceCacheState;
	FRadianceCacheState TranslucencyVolumeRadianceCacheState;

	FLumenWorldCacheState WorldCache;

	void SafeRelease()
	{
		ScreenProbeGatherState.SafeRelease();
		ReSTIRGatherState.SafeRelease();
		ReflectionState.SafeRelease();
		TranslucentReflectionState.SafeRelease();
		WaterReflectionState.SafeRelease();

		TranslucencyVolume0.SafeRelease();
		TranslucencyVolume1.SafeRelease();

		RadianceCacheState.ReleaseTextures();
		TranslucencyVolumeRadianceCacheState.ReleaseTextures();
		PrevTranslucencyGridSize = FIntVector::ZeroValue;

		WorldCache.SafeRelease();
	}

#if WITH_MGPU
	void GatherCrossGPUTransferResources(TArray<TRefCountPtr<IPooledRenderTarget>, SceneRenderingAllocator>& OutTextures, TArray<TRefCountPtr<FRDGPooledBuffer>, SceneRenderingAllocator>& OutBuffers) const
	{
		if (TranslucencyVolume0)
		{
			OutTextures.Add(TranslucencyVolume0);
		}

		if (TranslucencyVolume1)
		{
			OutTextures.Add(TranslucencyVolume1);
		}

		ScreenProbeGatherState.GatherCrossGPUTransferTextures(OutTextures);
		ReflectionState.GatherCrossGPUTransferTextures(OutTextures);
		TranslucentReflectionState.GatherCrossGPUTransferTextures(OutTextures);
		RadianceCacheState.GatherCrossGPUTransferResources(OutTextures, OutBuffers);
		TranslucencyVolumeRadianceCacheState.GatherCrossGPUTransferResources(OutTextures, OutBuffers);
	}
#endif  // WITH_MGPU

	uint64 GetGPUSizeBytes(bool bLogSizes) const;
};

BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FLumenCardPassUniformParameters, RENDERER_API)
	SHADER_PARAMETER_STRUCT(FSceneTextureUniformParameters, SceneTextures)
	SHADER_PARAMETER_STRUCT(FForwardLightUniformParameters, Forward)
	SHADER_PARAMETER_RDG_UNIFORM_BLOCK(float4, EyeAdaptationBuffer, 2)
	SHADER_PARAMETER(float, CachedLightingPreExposure)
	SHADER_PARAMETER_TEXTURE(Texture2D, PreIntegratedGFTexture)
	SHADER_PARAMETER_SAMPLER(SamplerState, PreIntegratedGFSampler)
END_GLOBAL_SHADER_PARAMETER_STRUCT()
