// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "RenderGraphDefinitions.h"
#include "CoreMinimal.h"

#if RHI_RAYTRACING

class FGPUScene;
struct FRayTracingCullingParameters;
struct FDFVector3;

/*
* 
* Each FRayTracingGeometryInstance can translate to multiple native TLAS instances (see FRayTracingGeometryInstance::NumTransforms).
* 
* The FRayTracingGeometryInstance array (ie: FRayTracingScene::Instances) used to create FRayTracingSceneRHI
* can have mix of instances using GPUScene or CPU transforms.
* In order to reduce the number of dispatches to build the native RayTracing Instance Buffer,
* the upload buffer containing FRayTracingInstanceDescriptor is split in 2 sections, [GPUSceneInstances] [CPUInstances].
* This way native GPUScene and CPU instance descriptors can be built in a single dispatch per type.
* 
* If the ray tracing scene contains multiple layers, the instance buffer is divided into multiple subranges as expected by the RHI.
* 
*/

struct FRayTracingInstanceDescriptor
{
	uint32 GPUSceneInstanceOrTransformIndex;
	uint32 OutputDescriptorIndex;
	uint32 AccelerationStructureIndex;
	uint32 InstanceId;
	uint32 InstanceMaskAndFlags;
	uint32 InstanceContributionToHitGroupIndex;
	uint32 bApplyLocalBoundsTransform;
};

struct FRayTracingInstanceGroup
{
	uint32 BaseInstanceIndex : 30;
	uint32 bIncrementUserDataPerInstance : 1;
	uint32 bReuseInstance : 1;
};

static_assert(sizeof(FRayTracingInstanceGroup) == sizeof(uint32), "FRayTracingInstanceGroup is expected be same size as uint32.");

struct FRayTracingInstanceGroupEntryRef
{
	uint32 GroupIndex;
	uint32 BaseIndexInGroup;
};

struct FRayTracingSceneInitializationData
{
	uint32 NumGPUInstanceGroups;
	uint32 NumCPUInstanceGroups;
	uint32 NumGPUInstanceDescriptors;
	uint32 NumCPUInstanceDescriptors;
	uint32 NumNativeGPUSceneInstances;
	uint32 NumNativeCPUInstances;

	UE_DEPRECATED(5.6, "No longer used. Use FShaderBindingTable instead.")
	uint32 TotalNumSegments;

	// index of each instance geometry in ReferencedGeometries
	TArray<uint32> InstanceGeometryIndices;
	// base offset of each instance entries in the instance upload buffer
	TArray<uint32> BaseUploadBufferOffsets;
	// prefix sum of `Instance.NumTransforms` for all instances in this scene
	TArray<uint32> BaseInstancePrefixSum;
	// reference to corresponding instance group entry
	TArray<FRayTracingInstanceGroupEntryRef> InstanceGroupEntryRefs;

	// Unique list of geometries referenced by all instances in this scene.
	// Any referenced geometry is kept alive while the scene is alive.
	TArray<FRHIRayTracingGeometry*> ReferencedGeometries;

	UE_DEPRECATED(5.5, "No longer used as 'inline SBT' is managed using FShaderBindingTable.")
	TArray<FRHIRayTracingGeometry*> PerInstanceGeometries;

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FRayTracingSceneInitializationData() = default;
	FRayTracingSceneInitializationData(const FRayTracingSceneInitializationData&) = default;
	FRayTracingSceneInitializationData& operator=(const FRayTracingSceneInitializationData&) = default;
	FRayTracingSceneInitializationData(FRayTracingSceneInitializationData&&) = default;
	FRayTracingSceneInitializationData& operator=(FRayTracingSceneInitializationData&&) = default;
	~FRayTracingSceneInitializationData() = default;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

RENDERER_API FRayTracingSceneInitializationData BuildRayTracingSceneInitializationData(TConstArrayView<FRayTracingGeometryInstance> Instances);

// Helper function to fill upload buffers required by BuildRayTracingInstanceBuffer with instance descriptors
// Transforms of CPU instances are copied to OutTransformData
RENDERER_API void FillRayTracingInstanceUploadBuffer(
	FVector PreViewTranslation,
	TConstArrayView<FRayTracingGeometryInstance> Instances,
	TConstArrayView<uint32> InstanceGeometryIndices,
	TConstArrayView<uint32> BaseUploadBufferOffsets,
	TConstArrayView<uint32> BaseInstancePrefixSum,
	TConstArrayView<FRayTracingInstanceGroupEntryRef> InstanceGroupEntryRefs,
	uint32 NumGPUInstanceGroups,
	uint32 NumCPUInstanceGroups,
	uint32 NumGPUInstanceDescriptors,
	uint32 NumCPUInstanceDescriptors,
	TArrayView<FRayTracingInstanceGroup> OutInstanceGroupUploadData,
	TArrayView<FRayTracingInstanceDescriptor> OutInstanceUploadData,
	TArrayView<FVector4f> OutTransformData);

UE_DEPRECATED(5.6, "No longer need to provide RayTracingSceneRHI.")
inline void FillRayTracingInstanceUploadBuffer(
	FRayTracingSceneRHIRef RayTracingSceneRHI,
	FVector PreViewTranslation,
	TConstArrayView<FRayTracingGeometryInstance> Instances,
	TConstArrayView<uint32> InstanceGeometryIndices,
	TConstArrayView<uint32> BaseUploadBufferOffsets,
	TConstArrayView<uint32> BaseInstancePrefixSum,
	uint32 NumNativeGPUSceneInstances,
	uint32 NumNativeCPUInstances,
	TArrayView<FRayTracingInstanceDescriptor> OutInstanceUploadData,
	TArrayView<FVector4f> OutTransformData)
{
	FillRayTracingInstanceUploadBuffer(
		PreViewTranslation,
		Instances,
		InstanceGeometryIndices,
		BaseUploadBufferOffsets,
		BaseInstancePrefixSum,
		{},
		0,
		0,
		NumNativeGPUSceneInstances,
		NumNativeCPUInstances,
		{},
		OutInstanceUploadData,
		OutTransformData);
}

RENDERER_API void BuildRayTracingInstanceBuffer(
	FRHICommandList& RHICmdList,
	const FGPUScene* GPUScene,
	const FDFVector3& PreViewTranslation,
	FRHIUnorderedAccessView* InstancesUAV,
	FRHIShaderResourceView* InstanceGroupUploadSRV,
	FRHIShaderResourceView* InstanceUploadSRV,
	FRHIShaderResourceView* AccelerationStructureAddressesSRV,
	FRHIShaderResourceView* CPUInstanceTransformSRV,
	uint32 NumNativeGPUSceneInstances,
	uint32 NumNativeCPUInstances,
	uint32 NumGPUGroups,
	uint32 NumCPUGroups,
	uint32 NumGPUInstanceDescriptors,
	uint32 NumCPUInstanceDescriptors,
	const FRayTracingCullingParameters* CullingParameters,
	FRHIUnorderedAccessView* OutputStatsUAV,
	uint32 OutputStatsOffset,
	FRHIUnorderedAccessView* DebugInstanceGPUSceneIndexUAV);

UE_DEPRECATED(5.6, "Need to provide InstanceGroupUploadSRV.")
inline void BuildRayTracingInstanceBuffer(
	FRHICommandList& RHICmdList,
	const FGPUScene* GPUScene,
	const FDFVector3& PreViewTranslation,
	FRHIUnorderedAccessView* InstancesUAV,
	FRHIShaderResourceView* InstanceUploadSRV,
	FRHIShaderResourceView* AccelerationStructureAddressesSRV,
	FRHIShaderResourceView* CPUInstanceTransformSRV,
	uint32 NumNativeGPUSceneInstances,
	uint32 NumNativeCPUInstances,
	const FRayTracingCullingParameters* CullingParameters,
	FRHIUnorderedAccessView* OutputStatsUAV,
	FRHIUnorderedAccessView* DebugInstanceGPUSceneIndexUAV)
{
	BuildRayTracingInstanceBuffer(
		RHICmdList,
		GPUScene,
		PreViewTranslation,
		InstancesUAV,
		nullptr,
		InstanceUploadSRV,
		AccelerationStructureAddressesSRV,
		CPUInstanceTransformSRV,
		NumNativeGPUSceneInstances,
		NumNativeCPUInstances,
		0,
		0,
		0,
		0,
		CullingParameters,
		OutputStatsUAV,
		0,
		DebugInstanceGPUSceneIndexUAV);
}

#endif // RHI_RAYTRACING