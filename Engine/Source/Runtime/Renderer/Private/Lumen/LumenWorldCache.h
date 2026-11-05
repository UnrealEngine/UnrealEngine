// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"
#include "ShaderParameterMacros.h"

class FRHIRayTracingShader;
class FSceneViewFamily;
class FViewInfo;
struct FLumenSceneFrameTemporaries;
enum EShaderPlatform : uint16;

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheCommonParameters, )
	SHADER_PARAMETER(uint32, LumenWorldCacheMaxEntries)
	SHADER_PARAMETER(uint32, LumenWorldCacheHashToIndexShift)
	SHADER_PARAMETER(uint32, LumenWorldCacheMark)
	SHADER_PARAMETER(uint32, LumenWorldCacheFilterLookup)
	SHADER_PARAMETER(float, LumenWorldCacheCellSize)
	SHADER_PARAMETER(float, LumenWorldCachePreExposure)
	SHADER_PARAMETER(float, LumenWorldCacheOneOverPreExposure)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheQuantizationError)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheTranslatedWorldToCacheOffset)
	SHADER_PARAMETER(FIntVector, LumenWorldCacheSnappedCameraCellCoord)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheSnappedCameraTranslatedWorldPosition)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheSnappedCameraRelativeCacheOrigin)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheSamplingParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, Common)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, RWLumenWorldCacheHashKeys)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint2>, RWLumenWorldCacheSurfacePoints)
	SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<uint>, RWLumenWorldCacheEntryStates)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float3>, LumenWorldCacheLighting)
END_SHADER_PARAMETER_STRUCT()

// Per-view frame temporary data
class FLumenWorldCacheViewContext
{
public:
	const FViewInfo* View = nullptr;

	FRDGBufferRef HashKeys = nullptr;
	FRDGBufferRef EntryStates = nullptr;
	FRDGBufferRef SurfacePoints = nullptr;
	FRDGBufferRef Lighting = nullptr;

	FRDGBufferUAVRef HashKeysSamplingUAV = nullptr;
	FRDGBufferUAVRef SurfacePointsSamplingUAV = nullptr;
	FRDGBufferUAVRef EntryStatesSamplingUAV = nullptr;

	FRDGBufferRef BrickHashKeys = nullptr;
	FRDGBufferRef BrickMasks = nullptr;
	FRDGBufferRef BrickPrioritySums = nullptr;

	uint32 MaxEntries = 0;
	uint32 MaxEntriesLog2 = 0;
	uint32 MaxBricksLog2 = 0;
	float CellSize = 1.0f;

	FVector CacheOrigin = FVector::ZeroVector;
	FVector HistoryCacheOrigin = FVector::ZeroVector;

	// Positions snapped to the MinClipmap level grid, used to avoid LWC precision issues in shaders
	FVector SnappedCameraPosition = FVector::ZeroVector;
	FIntVector SnappedCameraCellCoord = FIntVector::ZeroValue;

	bool bFrozen = false;
};

namespace LumenWorldCache
{
	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform);

	bool IsEnabled(const FSceneViewFamily& ViewFamily);

	void PrepareHardwareRayTracing(const FViewInfo& View, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	void SetSamplingParameters(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		int32 ViewIndex,
		const FLumenSceneFrameTemporaries& FrameTemporaries,
		FLumenWorldCacheSamplingParameters& OutParameters);
}
