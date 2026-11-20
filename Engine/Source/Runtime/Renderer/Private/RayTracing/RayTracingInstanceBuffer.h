// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RayTracingTypes.h"
#include "RenderGraphDefinitions.h"
#include "RHIUtilities.h"

#if RHI_RAYTRACING

class FGPUScene;
class FRDGBuilder;
struct FRayTracingCullingParameters;
struct FRayTracingGeometryInstance;

// The threadgroup size that must be used by compute shader processing FRayTracingInstanceGroup.
inline constexpr uint32 GRayTracingInstanceGroupSize = 64;

struct FRayTracingInstanceGroup
{
	uint32 BaseInstanceIndex : 30;
	uint32 bIncrementUserDataPerInstance : 1;
	uint32 bReuseInstance : 1;
};

static_assert(sizeof(FRayTracingInstanceGroup) == sizeof(uint32), "FRayTracingInstanceGroup is expected to be same size as uint32.");

struct FRayTracingInstanceGroupEntryRef
{
	uint32 GroupIndex;
	uint32 BaseIndexInGroup;
};

struct FRayTracingInstanceStreamInitializer
{
	TConstArrayView<FRayTracingGeometryInstance> Instances;
	TBitArray<> VisibleInstances;
	FVector PreViewTranslation = FVector::ZeroVector;
	bool bUseLightingChannels = false;
	bool bForceOpaque = false;
	bool bDisableTriangleCull = false;
};

struct FRayTracingInstanceStreamData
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
void BuildRayTracingInstanceStreamData(FRayTracingInstanceStreamInitializer Initializer, FRayTracingInstanceStreamData& OutData);

// Fills the upload buffers described by Data with instance descriptors. Transforms of CPU instances are copied to OutTransformData.
void FillRayTracingInstanceUploadBuffer(
	const FRayTracingInstanceStreamData& Data,
	TArrayView<FRayTracingInstanceGroup> OutInstanceGroupUploadData,
	TArrayView<FRayTracingInstanceDescriptor> OutInstanceUploadData,
	TArrayView<FVector4f> OutTransformData);

struct FRayTracingInstanceStreamBuildParams
{
	FRDGBufferUAVRef InstancesUAV = nullptr;
	FRDGBufferUAVRef HitGroupContributionsUAV = nullptr;
	FRDGBufferUAVRef InstanceExtraDataUAV = nullptr;
	uint32 MaxNumInstances = 0;
	const FGPUScene* GPUScene = nullptr;
	const FRayTracingCullingParameters* CullingParameters = nullptr;
	uint32 BaseOutputInstanceIndex = 0; // Ignored when bCompactOutput is true
	bool bCompactOutput = false;

	// Range reserved at the end of the output buffer for instances whose existence is only known on the GPU.
	FRDGBufferUAVRef AppendInstanceAllocatorUAV = nullptr;
	uint32 AppendBaseOutputInstanceIndex = 0; // Ignored when bCompactOutput is true
	uint32 MaxAppendInstances = 0;

	FRDGBufferUAVRef OutputStatsUAV = nullptr;
	uint32 OutputStatsOffset = 0;
	ERDGPassFlags ComputePassFlags = ERDGPassFlags::Compute;
};

// One instance stream: its upload layout, the upload and BLAS address buffers, and the dispatch that writes its range of the TLAS instance buffer.
// The RDG passes added by the fill and build functions reference this object, so it must outlive graph execution.
class FRayTracingInstanceStream
{
public:

	FRayTracingInstanceStream() = default;
	FRayTracingInstanceStream(const FRayTracingInstanceStream&) = delete;
	FRayTracingInstanceStream& operator=(const FRayTracingInstanceStream&) = delete;
	FRayTracingInstanceStream(FRayTracingInstanceStream&&) = default;
	FRayTracingInstanceStream& operator=(FRayTracingInstanceStream&&) = default;

	void Init(FRayTracingInstanceStreamInitializer Initializer);

	void FillUploadBuffer(FRDGBuilder& GraphBuilder);
	void FillAccelerationStructureAddressesBuffer(FRDGBuilder& GraphBuilder);

	// Both fill functions must be called first. The append fields of Params are not used by this stream.
	void Build(FRDGBuilder& GraphBuilder, const FRayTracingInstanceStreamBuildParams& Params);

	// Number of TLAS instances written by this stream, including those culled on the GPU.
	uint32 GetNumTLASInstances() const
	{
		return Data.NumTLASInstances;
	}

	FRayTracingInstanceStreamData& GetData()
	{
		return Data;
	}

	const FRayTracingInstanceStreamData& GetData() const
	{
		return Data;
	}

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
