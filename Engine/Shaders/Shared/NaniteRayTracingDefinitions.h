// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef __cplusplus
#define UINT32_TYPE uint32
#define UINT64_TYPE uint64
#else
#define UINT32_TYPE uint
#define UINT64_TYPE uint64_t
#endif

#define NANITE_RAYTRACING_CUT_REQUEST_INDEX_BITS	32
#define NANITE_RAYTRACING_CLUSTER_COUNT_NOT_EMITTED (~0U)

// Reference error of a resource no instance needs this frame. Real errors are positive floats, whose bits are always lower.
#define NANITE_RAYTRACING_UNREFERENCED_ERROR (~0U)

// --- Stats ---------------------------------------------------------------------------------------------------------

#define NANITERT_STAT_BLAS_BUILD_COUNT		0
#define NANITERT_STAT_BLAS_UNUSED_COUNT		1
#define NANITERT_STAT_BLAS_SKIPPED_COUNT    2
#define NANITERT_STAT_BLAS_CACHED_COUNT		3
#define NANITERT_STAT_BLAS_CACHED_SIZE		4
#define NANITERT_STAT_BLAS_STAGING_SIZE		5
#define NANITERT_STAT_CLAS_BUILD_COUNT		6
#define NANITERT_STAT_APPEND_INSTANCE_PEAK	7
#define NANITERT_STAT_ASSEMBLY_RUN_PEAK     8
#define NANITERT_STAT_COLLAPSE_USED_COUNT   9   // Assembly collapse slot BLASes needed this frame (see IsCutRequestUsed).
#define NANITERT_STAT_COLLAPSE_GUARD_COUNT  10  // Assembly part entry slices a collapse slot cut would have entered. Must stay 0.
// Assembly instances, summed over every instance buffer build of the frame.
// Visible = reference (slot 0) + collapsed (collapse slot).
#define NANITERT_STAT_ASSEMBLY_INSTANCE_COUNT           11  // Visible assembly instances.
#define NANITERT_STAT_ASSEMBLY_COLLAPSE_COUNT           12  // Using the collapse slot.
#define NANITERT_STAT_ASSEMBLY_PARTS_COUNT              13  // Using slot 0 and appending part instances.
#define NANITERT_STAT_ASSEMBLY_MISSED_COLLAPSE_COUNT    14  // Subset of NANITERT_STAT_ASSEMBLY_PARTS_COUNT that wanted the collapse slot, but it had no BLAS this frame.
#define NANITERT_STAT_ASSEMBLY_MAX_PART_SLOTS           15  // Largest part slot range (ActiveBLASIndexEnd - 1) of an appending instance.
#define NANITERT_STAT_NUM                               16

// --- Cluster Operations API Structures -----------------------------------------------------------------------------

typedef UINT64_TYPE GPU_VIRTUAL_ADDRESS;

struct GPU_VIRTUAL_ADDRESS_AND_STRIDE
{
	GPU_VIRTUAL_ADDRESS StartAddress;
	UINT64_TYPE         StrideInBytes;
}; // 16 bytes

// Per-triangle flags in the top bits of GeometryIndexAndFlags (NVAPI_D3D12_RAYTRACING_MULTI_INDIRECT_CLUSTER_OPERATION_GEOMETRY_FLAGS)
#define RAYTRACING_CLUSTER_OPS_GEOMETRY_FLAG_CULL_DISABLE (1u << 29)

struct RAYTRACING_CLUSTER_OPS_MOVE_DESC // NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_MOVE_ARGS
{
	GPU_VIRTUAL_ADDRESS SrcAccelerationStructure; // GPUVA of the object to move
}; // 8 bytes

struct RAYTRACING_CLUSTER_OPS_BUILD_CLAS_DESC // NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_TRIANGLE_CLUSTER_ARGS
{
	UINT32_TYPE ClusterId;
	UINT32_TYPE ClusterFlags;

	UINT32_TYPE TriangleCount : 9;
	UINT32_TYPE VertexCount: 9;
	UINT32_TYPE PositionTruncateBitCount : 6;
	UINT32_TYPE IndexFormat : 4;
	UINT32_TYPE OpacityMicromapIndexFormat : 4;

	UINT32_TYPE BaseGeometryIndexAndFlags;

	UINT32_TYPE IndexBufferStride : 16;
	UINT32_TYPE VertexBufferStride : 16;

	UINT32_TYPE GeometryIndexAndFlagsBufferStride : 16;
	UINT32_TYPE OpacityMicromapIndexBufferStride : 16;

	GPU_VIRTUAL_ADDRESS IndexBuffer;
	GPU_VIRTUAL_ADDRESS VertexBuffer;
	GPU_VIRTUAL_ADDRESS GeometryIndexAndFlagsBuffer;
	GPU_VIRTUAL_ADDRESS OpacityMicromapArray;
	GPU_VIRTUAL_ADDRESS OpacityMicromapIndexBuffer;
}; // 64 bytes

struct RAYTRACING_CLUSTER_OPS_BUILD_CLAS_TEMPLATE_DESC // NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_TRIANGLE_TEMPLATE_ARGS
{
	UINT32_TYPE ClusterId;
	UINT32_TYPE ClusterFlags;

	UINT32_TYPE TriangleCount : 9;
	UINT32_TYPE VertexCount : 9;
	UINT32_TYPE PositionTruncateBitCount : 6;
	UINT32_TYPE IndexFormat : 4;
	UINT32_TYPE OpacityMicromapIndexFormat : 4;

	UINT32_TYPE BaseGeometryIndexAndFlags;

	UINT32_TYPE IndexBufferStride : 16;
	UINT32_TYPE VertexBufferStride : 16;

	UINT32_TYPE GeometryIndexAndFlagsBufferStride  : 16;
	UINT32_TYPE OpacityMicromapIndexBufferStride : 16;

	GPU_VIRTUAL_ADDRESS IndexBuffer;
	GPU_VIRTUAL_ADDRESS VertexBuffer;
	GPU_VIRTUAL_ADDRESS GeometryIndexAndFlagsBuffer;
	GPU_VIRTUAL_ADDRESS OpacityMicromapArray;
	GPU_VIRTUAL_ADDRESS OpacityMicromapIndexBuffer;
	GPU_VIRTUAL_ADDRESS InstantiationBoundingBoxLimit;
}; // 72 bytes

struct RAYTRACING_CLUSTER_OPS_INSTANTIATE_CLAS_TEMPLATE_DESC // NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_INSTANTIATE_TEMPLATE_ARGS
{
	UINT32_TYPE ClusterIdOffset;
	UINT32_TYPE GeometryIndexOffset;

	GPU_VIRTUAL_ADDRESS ClusterTemplate;
	GPU_VIRTUAL_ADDRESS_AND_STRIDE VertexBuffer;
}; // 32 bytes

struct RAYTRACING_CLUSTER_OPS_BUILD_BLAS_DESC // NVAPI_D3D12_RAYTRACING_ACCELERATION_STRUCTURE_MULTI_INDIRECT_CLUSTER_ARGS
{
	UINT32_TYPE ClusterCount;
	UINT32_TYPE Reserved;
	GPU_VIRTUAL_ADDRESS ClusterVAs; // Array of CLAS addresses
}; // 16 bytes

// --- Nanite Ray Tracing Structures -----------------------------------------------------------------------------

struct FNaniteRayTracingPageData
{
	UINT32_TYPE BaseCLASDataIndex;
	UINT32_TYPE NumClusters;
	UINT32_TYPE NumAllocatedBlocks;
};

struct FNaniteRayTracingASData
{
	GPU_VIRTUAL_ADDRESS Address;
	UINT32_TYPE Size;
	UINT32_TYPE AllocationIndex;
};

struct FNaniteRayTracingResourceData
{
	// Highest BLAS slot active in this frame's cut + 1. Slot 0 is the base, slot 1 + T is the assembly part instance of assembly transform T.
	// Slots below it can still be null, so it bounds the instance's TLAS instances rather than counting them.
	UINT32_TYPE ActiveBLASIndexEnd;

	// BLAS slot of the assembly collapse slot when its BLAS is available this frame, 0 otherwise.
	// It is a single BLAS without assembly part instances, so an instance using it is a single TLAS instance.
	UINT32_TYPE CollapseBLASIndex;
};

// Run of consecutive assembly part instances of a single ray tracing instance (produced by NaniteRayTracingBuildInstanceBufferCS and
// expanded into one TLAS instance per part instance by NaniteRayTracingAppendAssemblyInstancesCS).
// With assembly part sharing, part instances of the same part read the same part BLAS.
struct FNaniteRayTracingAssemblyInstanceRun
{
	UINT32_TYPE SourceGroupIndex;		// Instance group the source descriptor belongs to.
	UINT32_TYPE SourceGroupThreadIndex;	// Thread index within that group, needed to undo the run length encoding.
	UINT32_TYPE BaseBLASIndex;			// BLAS slot of the first part instance covered by the run (1 + its assembly transform index).
	UINT32_TYPE NumBLAS;				// Number of part instances covered. The last run of an instance is partial.
};

#define NANITE_RAYTRACING_ASDATA_ALLOCATION_INDEX_OFFSET 12u
#define NANITE_RAYTRACING_RESOURCE_ACTIVE_BLAS_INDEX_END_OFFSET 0u
#define NANITE_RAYTRACING_RESOURCE_COLLAPSE_BLAS_INDEX_OFFSET 4u

// Assembly collapse slot selection: 2 bits per GPUScene instance, written by CalculateReferenceErrorCS for every view of the frame.
// An instance uses the collapse slot when only FAR is set, ie. every view has it at or past the collapse error.
#define NANITE_RAYTRACING_COLLAPSE_NEAR					1u
#define NANITE_RAYTRACING_COLLAPSE_FAR					2u
#define NANITE_RAYTRACING_COLLAPSE_INSTANCES_PER_WORD	16u

#ifdef __cplusplus
static_assert(offsetof(FNaniteRayTracingASData, AllocationIndex) == NANITE_RAYTRACING_ASDATA_ALLOCATION_INDEX_OFFSET, "NANITE_RAYTRACING_ASDATA_ALLOCATION_INDEX_OFFSET needs to be updated");
static_assert(offsetof(FNaniteRayTracingResourceData, ActiveBLASIndexEnd) == NANITE_RAYTRACING_RESOURCE_ACTIVE_BLAS_INDEX_END_OFFSET, "NANITE_RAYTRACING_RESOURCE_ACTIVE_BLAS_INDEX_END_OFFSET needs to be updated");
static_assert(offsetof(FNaniteRayTracingResourceData, CollapseBLASIndex) == NANITE_RAYTRACING_RESOURCE_COLLAPSE_BLAS_INDEX_OFFSET, "NANITE_RAYTRACING_RESOURCE_COLLAPSE_BLAS_INDEX_OFFSET needs to be updated");
#endif // __cplusplus

struct FClusterStreamOutRequest
{
	UINT32_TYPE GPUPageIndex;
	UINT32_TYPE ClusterIndex;
	UINT32_TYPE VertexBufferOffset;
	UINT32_TYPE IndexBufferOffset;
	UINT32_TYPE GeometryIndexAndFlagsBufferOffset;
	UINT32_TYPE SegmentMappingOffset;
};

struct FGeometryClusterCutRequest
{
	UINT32_TYPE HierarchyOffset;
	UINT32_TYPE BaseAddressIndex;
	UINT32_TYPE BLASDataIndex;
	UINT32_TYPE BaseBLASDataIndex;
	UINT32_TYPE RuntimeResourceID;
	UINT32_TYPE MaxClusters;
	UINT32_TYPE AssemblyTransformOffset;
	UINT32_TYPE NumAssemblyTransforms;

	// Assembly part sharing (NANITE_RAYTRACING_INVALID_OFFSET when the geometry builds one BLAS per assembly transform).
	// Requests of a sharing geometry are the base followed by one request per assembly part.
	UINT32_TYPE AssemblyPartDataOffset;
	UINT32_TYPE NumAssemblyParts;
	UINT32_TYPE AssemblyPartIndex;		// NANITE_RAYTRACING_INVALID_OFFSET for the base request.

	// Assembly collapse slot: the last request of an assembly, which cuts the base mesh at the assembly's collapse error.
	// Its cut has no assembly part instances. It is its own BLAS cache and rebuild unit (BaseBLASDataIndex == BLASDataIndex) and
	// doesn't take part in assembly part sharing.
	UINT32_TYPE CollapseBLASIndex;		// BLAS slot of the request relative to the geometry's first BLAS data entry. 0 for every other request.
	UINT32_TYPE CollapseCutError;		// Float bits of the collapse slot's cut error. 0 when the slot isn't wanted this frame.
										// The CPU uploads 1 for a wanted slot and NaniteRayTracingPatchCollapseCutErrorsCS replaces it with the GPU computed error.
};

#define NANITE_RAYTRACING_INVALID_OFFSET (~0U)

// Assembly geometry that shares one BLAS per assembly part between its assembly transforms.
// Its BLAS data entries are [base][one record per assembly transform][one build per assembly part]: 
// the records are what instances read, and NaniteRayTracingFillAssemblyTransformBLASDataCS points each one at its part's build.
// Its assembly part data (uints at AssemblyPartDataOffset) is [TransformToPart: NumAssemblyTransforms][PresentBits: one bit per transform]
// [MaxScale: NumAssemblyParts][ClaimedBits: one bit per part]. Only TransformToPart is written by the CPU.
struct FNaniteRayTracingAssemblyGeometry
{
	UINT32_TYPE BLASDataOffset;
	UINT32_TYPE AssemblyPartDataOffset;
	UINT32_TYPE NumAssemblyTransforms;
	UINT32_TYPE NumAssemblyParts;
	UINT32_TYPE RuntimeResourceID;
};

// Assembly whose collapse error NaniteRayTracingComputeAssemblyCollapseErrorCS computes from its hierarchy on the GPU.
struct FNaniteRayTracingCollapseErrorScanItem
{
	UINT32_TYPE HierarchyOffset;
	UINT32_TYPE NumHierarchyNodes;
	UINT32_TYPE AssemblyTransformOffset;
	UINT32_TYPE RuntimeResourceID;
};

// Collapse errors are stored per root page as the owner's RuntimeResourceID followed by the error's float bits.
// An entry whose owner isn't the reader's resource reads as 0 (no collapse slot), so entries are never cleared when root pages are reused.
#define NANITE_RAYTRACING_COLLAPSE_ERROR_ENTRY_SIZE 8u

struct FAllocateClustersRequest
{
	UINT32_TYPE BaseCLASIndex;
	UINT32_TYPE NumClusters;
	UINT32_TYPE GPUPageIndex;
	UINT32_TYPE Version;
};

struct FFreeClustersRequest
{
	UINT32_TYPE GPUPageIndex;
};

#define NANITE_RAYTRACING_PAGE_ALLOC_FLAG_NONE 0x0
#define NANITE_RAYTRACING_PAGE_ALLOC_FLAG_ALLOCATED 0x1

struct FNaniteRayTracingPageAllocationResult
{
	UINT32_TYPE GPUPageIndex;
	UINT32_TYPE Version;
	UINT32_TYPE NumRequiredBlocks;
	UINT32_TYPE Flags; // NANITE_RAYTRACING_PAGE_ALLOC_FLAG_*
};

struct FStreamingTraversalRequest
{
	UINT32_TYPE HierarchyOffset;
	UINT32_TYPE RuntimeResourceID;
	UINT32_TYPE AssemblyTransformOffset;
};

// Cache request size that leaves the slot's allocation as the CPU currently holds it. Requests are processed several frames after the GPU writes them,
// so echoing the size seen in the allocation table could undo a newer request. Never a valid size since sizes are multiples of the AS alignment.
#define NANITE_RAYTRACING_AS_CACHE_REQUEST_KEEP 0xFFFFFFFFu

struct FNaniteRayTracingASCacheRequest
{
	UINT32_TYPE Size;	// Bytes to allocate, 0 to release, or NANITE_RAYTRACING_AS_CACHE_REQUEST_KEEP
};

struct FNaniteRayTracingASCacheEntry
{
	UINT32_TYPE ByteSize;            // (0 = empty slot)
	UINT32_TYPE ByteOffset;
	UINT32_TYPE UpdateSequenceId; 	 // Incremented by CPU to force invalidation
};

struct FNaniteRayTracingASCacheMetadata
{
	UINT32_TYPE Key;
	UINT32_TYPE UpdateSequenceId;
};

