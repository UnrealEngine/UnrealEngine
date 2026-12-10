// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "RenderGraphFwd.h"
#include "ShaderParameterMacros.h"

class FRHIRayTracingShader;
class FSceneViewFamily;
class FViewInfo;
struct FLumenSceneFrameTemporaries;
struct FShaderCompilerEnvironment;
enum EShaderPlatform : uint16;
enum class EDiffuseIndirectMethod;

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheCommonParameters, )
	SHADER_PARAMETER(uint32, LumenWorldCacheMaxEntries)
	SHADER_PARAMETER(uint32, LumenWorldCacheMaxDataEntries)
	SHADER_PARAMETER(uint32, LumenWorldCacheHashToIndexShift)
	SHADER_PARAMETER(uint32, LumenWorldCacheFilterLookup)
	SHADER_PARAMETER(float, LumenWorldCacheFirstClipmapCellSize)
	SHADER_PARAMETER(float, LumenWorldCacheClipmapDistanceScaleSq)
	SHADER_PARAMETER(float, LumenWorldCachePreExposure)
	SHADER_PARAMETER(float, LumenWorldCacheOneOverPreExposure)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheQuantizationError)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheTranslatedWorldToCacheOffset)
	SHADER_PARAMETER(FIntVector, LumenWorldCacheSnappedCameraCellCoord)
	SHADER_PARAMETER(FVector3f, LumenWorldCacheSnappedCameraTranslatedWorldPosition)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FLumenWorldCacheSamplingParameters, )
	SHADER_PARAMETER_STRUCT_INCLUDE(FLumenWorldCacheCommonParameters, CommonParameters)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint2>, LumenWorldCacheHashTable)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, LumenWorldCacheLighting)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float4>, LumenWorldCacheIndirectLighting)
END_SHADER_PARAMETER_STRUCT()

// Per-view frame temporary data
class FLumenWorldCacheViewContext
{
public:
	const FViewInfo* View = nullptr;

	FRDGBufferRef HashTable = nullptr;
	FRDGBufferRef EntryState = nullptr;
	FRDGBufferRef Lighting = nullptr;
	FRDGBufferRef Accumulation = nullptr;

	// Optional indirect lighting without albedo for Lumen hit lighting, allocated only when it's stored
	FRDGBufferRef IndirectLighting = nullptr;
	FRDGBufferRef IndirectAccumulation = nullptr;

	// Data slot allocation
	FRDGBufferRef EntryInfo = nullptr;
	FRDGBufferRef FreeList = nullptr;
	FRDGBufferRef Allocator = nullptr;

	uint32 MaxEntries = 0;
	uint32 MaxDataEntries = 0;
	uint32 MaxEntriesLog2 = 0;
	float FirstClipmapRadius = 1.0f;
	uint32 ClipmapResolution = 2;

	FVector CacheOrigin = FVector::ZeroVector;
	FVector HistoryCacheOrigin = FVector::ZeroVector;

	// Positions snapped to the first clipmap grid, used to avoid LWC precision issues in shaders
	FVector SnappedCameraPosition = FVector::ZeroVector;
	FIntVector SnappedCameraCellCoord = FIntVector::ZeroValue;

	bool bFrozen = false;

	float GetFirstClipmapCellSize() const
	{
		return 2.0f * FirstClipmapRadius / ClipmapResolution;
	}
};

namespace LumenWorldCache
{
	bool ShouldCompileShaders(EShaderPlatform ShaderPlatform);

	bool IsEnabled(const FSceneViewFamily& ViewFamily);

	void PrepareHardwareRayTracing(const FViewInfo& View, EDiffuseIndirectMethod DiffuseIndirectMethod, TArray<FRHIRayTracingShader*>& OutRayGenShaders);

	void SetSamplingParameters(
		FRDGBuilder& GraphBuilder,
		const FViewInfo& View,
		int32 ViewIndex,
		const FLumenSceneFrameTemporaries& FrameTemporaries,
		FLumenWorldCacheSamplingParameters& OutParameters);
}
