// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderGraphDefinitions.h"
#include "RHIUtilities.h"
#include "RayTracingTypes.h"
#include "CoreMinimal.h"

#if RHI_RAYTRACING

class FGPUScene;
class FGPUSceneResourceParametersRHI;
class FRDGBuilder;
struct FRayTracingCullingParameters;
struct FDFVector3;

struct FRayTracingGeometryInstance;

// The threadgroup size that must be used by compute shader processing FRayTracingInstanceGroup.
UE_INTERNAL inline constexpr uint32 GRayTracingInstanceGroupSize = 64;

struct UE_INTERNAL FRayTracingInstanceGroup
{
	uint32 BaseInstanceIndex : 30;
	uint32 bIncrementUserDataPerInstance : 1;
	uint32 bReuseInstance : 1;
};

static_assert(sizeof(FRayTracingInstanceGroup) == sizeof(uint32), "FRayTracingInstanceGroup is expected to be same size as uint32.");

struct UE_INTERNAL FRayTracingInstanceGroupEntryRef
{
	uint32 GroupIndex;
	uint32 BaseIndexInGroup;
};

struct UE_INTERNAL FRayTracingInstanceStreamData
{
	TConstArrayView<FRayTracingGeometryInstance> Instances;
	TBitArray<> VisibleInstances;

	FVector PreViewTranslation = FVector::ZeroVector;
	bool bUseLightingChannels = false;
	bool bForceOpaque = false;
	bool bDisableTriangleCull = false;

	uint32 NumGPUInstanceGroups = 0;
	uint32 NumCPUInstanceGroups = 0;
	uint32 NumGPUInstanceDescriptors = 0;
	uint32 NumCPUInstanceDescriptors = 0;

	uint32 NumTLASInstances = 0;
	uint32 NumTransformsToUpload = 0;

	// index of each instance geometry in ReferencedGeometries
	TArray<uint32> InstanceGeometryIndices;
	// base offset of each instance entries in the instance upload buffer
	TArray<uint32> BaseUploadBufferOffsets;
	// prefix sum of `Instance.NumTransforms` for all instances in this stream
	TArray<uint32> BaseInstancePrefixSum;
	// reference to corresponding instance group entry
	TArray<FRayTracingInstanceGroupEntryRef> InstanceGroupEntryRefs;

	// Unique list of geometries referenced by all instances in this stream.
	// Any referenced geometry is kept alive while the scene is alive.
	TArray<FRHIRayTracingGeometry*> ReferencedGeometries;
};

// Computes the upload buffer layout for the visible instances of one stream.
UE_INTERNAL void BuildRayTracingInstanceStreamData(
	TConstArrayView<FRayTracingGeometryInstance> Instances,
	TBitArray<> VisibleInstances,
	FVector PreViewTranslation,
	bool bUseLightingChannels,
	bool bForceOpaque,
	bool bDisableTriangleCull,
	FRayTracingInstanceStreamData& OutData);

// Fills the upload buffers described by Data with instance descriptors. Transforms of CPU instances are copied to OutTransformData.
UE_INTERNAL void FillRayTracingInstanceUploadBuffer(
	const FRayTracingInstanceStreamData& Data,
	TArrayView<FRayTracingInstanceGroup> OutInstanceGroupUploadData,
	TArrayView<FRayTracingInstanceDescriptor> OutInstanceUploadData,
	TArrayView<FVector4f> OutTransformData);

struct FRayTracingInstanceBufferBuilderInitializer
{
	TConstArrayView<FRayTracingGeometryInstance> Instances;
	TBitArray<> VisibleInstances;
	FVector PreViewTranslation;
	bool bUseLightingChannels = false;
	bool bForceOpaque = false;
	bool bDisableTriangleCull = false;
};

struct FRayTracingInstanceBufferBuildParams
{
	FRDGBufferUAVRef InstancesUAV = nullptr;
	FRDGBufferUAVRef HitGroupContributionsUAV = nullptr;
	FRDGBufferUAVRef InstanceExtraDataUAV = nullptr;
	uint32 MaxNumInstances = 0;
	const FGPUScene* GPUScene = nullptr;
	const FRayTracingCullingParameters* CullingParameters = nullptr;
	uint32 BaseOutputInstanceIndex = 0; // Ignored when bCompactOutput is true
	bool bCompactOutput = false;
	FRDGBufferUAVRef OutputStatsUAV = nullptr;
	uint32 OutputStatsOffset = 0;
	ERDGPassFlags ComputePassFlags = ERDGPassFlags::Compute;
};

class FRayTracingInstanceBufferBuilder
{
public:

	RENDERER_API void Init(TConstArrayView<FRayTracingGeometryInstance> InInstances, FVector InPreViewTranslation);
	RENDERER_API void Init(FRayTracingInstanceBufferBuilderInitializer Initializer);

	RENDERER_API void FillRayTracingInstanceUploadBuffer(FRDGBuilder& GraphBuilder);
	RENDERER_API void FillAccelerationStructureAddressesBuffer(FRDGBuilder& GraphBuilder);

	RENDERER_API void BuildRayTracingInstanceBuffer(FRDGBuilder& GraphBuilder, const FRayTracingInstanceBufferBuildParams& Params);

	UE_DEPRECATED(5.9, "Use the FRDGBuilder overload instead.")
	RENDERER_API void FillRayTracingInstanceUploadBuffer(FRHICommandList& RHICmdList);
	UE_DEPRECATED(5.9, "Use the FRDGBuilder overload instead.")
	RENDERER_API void FillAccelerationStructureAddressesBuffer(FRHICommandList& RHICmdList);

	UE_DEPRECATED(5.9, "Use the FRDGBuilder overload instead.")
	RENDERER_API void BuildRayTracingInstanceBuffer(
		FRHICommandList& RHICmdList,
		const FGPUScene* GPUScene,
		const FGPUSceneResourceParametersRHI* GPUSceneParameters,
		const FRayTracingCullingParameters* CullingParameters,
		FRHIUnorderedAccessView* InstancesUAV,
		FRHIUnorderedAccessView* HitGroupContributionsUAV,
		uint32 MaxNumInstances,
		FRHIShaderResourceView* NaniteBLASDataSRV,
		bool bCompactOutput,
		FRHIUnorderedAccessView* OutputStatsUAV,
		uint32 OutputStatsOffset,
		FRHIUnorderedAccessView* InstanceExtraDataUAV);

	uint32 GetMaxNumInstances() const { return Data.NumTLASInstances; }

	TConstArrayView<FRHIRayTracingGeometry*> GetReferencedGeometries() const { return Data.ReferencedGeometries; }
	
	TArrayView<uint32> GetInstanceGeometryIndices() { return Data.InstanceGeometryIndices; }
	TConstArrayView<uint32> GetInstanceGeometryIndices() const { return Data.InstanceGeometryIndices; }

	UE_DEPRECATED(6.0, "Should no longer be used.")
	TConstArrayView<uint32> GetBaseInstancePrefixSum() const { return Data.BaseInstancePrefixSum; }

private:

	FRayTracingInstanceStreamData Data;

	FBufferRHIRef InstanceGroupUploadBuffer;
	FShaderResourceViewRHIRef InstanceGroupUploadSRV;

	FBufferRHIRef InstanceUploadBuffer;
	FShaderResourceViewRHIRef InstanceUploadSRV;

	FBufferRHIRef TransformUploadBuffer;
	FShaderResourceViewRHIRef TransformUploadSRV;

	FByteAddressBuffer AccelerationStructureAddressesBuffer;
};

#endif // RHI_RAYTRACING
