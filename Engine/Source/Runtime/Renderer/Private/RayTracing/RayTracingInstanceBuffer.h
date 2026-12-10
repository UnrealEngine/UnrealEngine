// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RayTracingTypes.h"
#include "RenderGraphDefinitions.h"
#include "RHIUtilities.h"

#if RHI_RAYTRACING

class FGPUScene;
class FRayTracingGeometryTable;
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

// Scene-wide changes to the instance flags, baked into instance descriptors and persistent records.
enum class ERayTracingInstanceFlagModifiers : uint8
{
	None = 0,
	// Instances without the default lighting channel lose ForceOpaque, so lighting channels can be filtered in any-hit shaders.
	LightingChannels = 1 << 0,
	ForceOpaque = 1 << 1,
	DisableTriangleCull = 1 << 2,
};

ENUM_CLASS_FLAGS(ERayTracingInstanceFlagModifiers);

FRayTracingPersistentInstanceRecord MakeRayTracingPersistentInstanceRecord(const FRayTracingGeometryInstance& Instance, uint32 GeometrySlot, ERayTracingInstanceFlagModifiers FlagModifiers);

// Persistent records of the cached section of a regular instance stream (the instances below MultiTransformMask.Num()).
// Their visible instances are written through FRayTracingPersistentInstanceGroups, ahead of the other instances of the stream.
struct FRayTracingInstanceStreamRecords
{
	// Marks the records with NumTransforms != 1.
	const TBitArray<>* MultiTransformMask = nullptr;

	// Records index the acceleration structure addresses by geometry slot, so geometries with a slot use it as their geometry index, and other geometries come after the slot range.
	const FRayTracingGeometryTable* GeometryTable = nullptr;

	// The geometry table slot of each record. The slots of the visible records give the stream's cached referenced geometries.
	TConstArrayView<uint32> CachedGeometrySlots;

	// Also fill InstanceGeometryIndices for the instances written from records (tracing feedback reads it).
	bool bWriteRecordGeometryIndices = false;
};

struct FRayTracingInstanceStreamInitializer
{
	TConstArrayView<FRayTracingGeometryInstance> Instances;
	TBitArray<> VisibleInstances;
	FVector PreViewTranslation = FVector::ZeroVector;
	bool bUseLightingChannels = false;
	bool bForceOpaque = false;
	bool bDisableTriangleCull = false;

	// Optional. Without it, every visible instance gets an instance descriptor and geometry indices index ReferencedGeometries.
	TOptional<FRayTracingInstanceStreamRecords> PersistentRecords;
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

	// TLAS instances written from persistent records, included in NumTLASInstances.
	uint32 NumPersistentTLASInstances = 0;

	// One entry per instance of the stream (indexed by SceneInstanceIndex, not by TLAS instance): 
	// - the index of its geometry in GetAccelerationStructureAddressGeometries(), which with persistent records is the geometry's table slot when it has one.
	// Only visible instances get a valid value, and instances written from persistent records only with bWriteRecordGeometryIndices (tracing feedback reads them). Other entries are uninitialized.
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

	// With persistent records, the geometry of each geometry index: one per slot (a referenced geometry for slots this stream doesn't use),
	// then the geometries without a slot. Without them, the geometry indices index ReferencedGeometries.
	TArray<FRHIRayTracingGeometry*> AccelerationStructureAddressGeometries;

	// Visible cached instances, written from their persistent records ahead of the other instances of the stream.
	TArray<FRayTracingPersistentInstanceGroup> PersistentInstanceGroups;

	// The geometries whose acceleration structure addresses InstanceGeometryIndices index.
	TConstArrayView<FRHIRayTracingGeometry*> GetAccelerationStructureAddressGeometries() const
	{
		return AccelerationStructureAddressGeometries.IsEmpty() ? TConstArrayView<FRHIRayTracingGeometry*>(ReferencedGeometries) : TConstArrayView<FRHIRayTracingGeometry*>(AccelerationStructureAddressGeometries);
	}
};

// Computes the upload buffer layout for the visible instances of one stream.
void BuildRayTracingInstanceStreamData(FRayTracingInstanceStreamInitializer Initializer, FRayTracingInstanceStreamData& OutData);

// Builds the persistent instance groups of the Nanite ray tracing stream, whose visible instances all have a persistent record and whose geometry is resolved on the GPU.
// MultiTransformMask marks the records with NumTransforms != 1.
// Initializer.PersistentRecords must be unset: Nanite geometries are resolved on the GPU rather than through a FRayTracingGeometryTable,
// so only the MultiTransformMask part of the records applies and it is passed directly.
void BuildRayTracingNaniteInstanceStreamData(FRayTracingInstanceStreamInitializer Initializer, const TBitArray<>& MultiTransformMask, FRayTracingInstanceStreamData& OutData);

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

	// FRayTracingPersistentInstanceRecord buffer indexed by cached instance. Required when the stream has persistent instance groups.
	FRDGBufferRef PersistentRecordsBuffer = nullptr;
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

	void BuildPersistentInstances(FRDGBuilder& GraphBuilder, const FRayTracingInstanceStreamBuildParams& Params);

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
