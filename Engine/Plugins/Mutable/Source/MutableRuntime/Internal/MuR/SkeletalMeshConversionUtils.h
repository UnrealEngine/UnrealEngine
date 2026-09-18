// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MuR/ManagedPointer.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "BoneIndices.h"


#define UE_API MUTABLERUNTIME_API 

//! Order of the unreal vertex buffers when in mutable data
#define MUTABLE_VERTEXBUFFER_POSITION	0
#define MUTABLE_VERTEXBUFFER_TANGENT	1
#define MUTABLE_VERTEXBUFFER_TEXCOORDS	2

class USkeletalMesh;
class FSkeletalMeshLODRenderData;
struct FMorphTargetLODModel;
struct FMorphTargetCompressedLODModel;

namespace UE::Mutable::Private
{
	class FSkeletalMesh;
	class FLOD;
	class FMesh;
	enum class EMorphUsageFlags : uint8;

namespace SkeletalMeshConversionUtils
{

	/*
	* Shared methods between mutable instance update and viewport mesh generation
	* These are the result of stripping up parts of the reference code to be able to share it on the two
	* current pipelines (instance update and USkeletal mesh generation for a mesh viewport)
	*/

	/**
	 * Prepares the render sections found on the InSkeletalMesh and sets them up accordingly what the InMutableMesh requires
	 * @param LODResource - LODRenderData whose sections are ought to be updated
	 * @param InMutableMesh - Mutable mesh to be used as reference for the section data update on the Skeletal Mesh
	 * @param InBoneMap - Bones of this LODResource, as reference skeleton bone indices, to be set as part of the sections.
	 * @return True if the operation was succesfull, false otherwise.
	 */
	UE_API bool SetupRenderSections(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh* InMutableMesh,
		TConstArrayView<FBoneIndexType> InBoneMap);

	/** Initializes the LODResource's VertexBuffers with dummy data to prepare it for streaming.
	 * @param LODResource - LODRenderData to update
	 * @param InMutableMesh - Mutable mesh to be used as reference for the section data update on the Skeletal Mesh
	 * @param bAllowCPUAccess - Keeps this LODs data on the CPU so it can be used for things such as sampling in FX.
	 */
	UE_API void InitVertexBuffersWithDummyData(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh* InMutableMesh,
		const bool bAllowCPUAccess);

	/** Performs a copy of the data found on the vertex buffers on the mutable mesh to the buffers of the skeletal mesh
	 * @param LODResource - LODRenderData to update
	 * @param InMutableMesh - Mutable mesh to be used as reference for the vertex data update on the Skeletal Mesh
	 * @param bAllowCPUAccess - Keeps this LODs data on the CPU so it can be used for things such as sampling in FX.
	 * @param bIsStreaming - Copy vertex buffers from LOD streamin request
	 */
	UE_API void CopyMutableVertexBuffers(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh* InMutableMesh,
		const bool bAllowCPUAccess,
		const bool bIsStreaming = false);

	/**
	 * Initializes the LODResource's IndexBuffers with dummy data to prepare it for streaming.
	 * @param LODResource - LODRenderData to be updated.
	 * @param InMutableMesh - The mutable mesh whose index buffers you want to work with
	 */
	UE_API void InitIndexBuffersWithDummyData(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh* InMutableMesh);

	/**
	 *Performs a copy of the data found on the index buffers on the mutable mesh to the buffers of the skeletal mesh
	 * @param LODResource - LODRenderData to be updated.
	 * @param InMutableMesh - The mutable mesh whose index buffers you want to work with
	 * @param bOutMarkRenderStateDirty
	 * @param RenderToMutableSectionIndexMap - Map form RenderSection Index to MutableSection Index. In case the optional is not set, the identity is used.
	 * @return True if the operation could be performed successfully, false if not.
	 */
	UE_API bool CopyMutableIndexBuffers(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh* InMutableMesh,
		bool& bOutMarkRenderStateDirty,
		TOptional<TConstArrayView<int32>> RenderToMutableSectionIndexMap = {});


	/**
	 *Performs a copy of the SkinWeightProfiles on the mutable mesh to the skeletal mesh
	 * @param LODResource - LODRenderData to be updated.
	 * @param Owner - Outer mesh of the LODResource.
	 * @param LODIndex - LOD Index of the LODResource.
	 * @param InMutableMesh - Mutable mesh to be used to initialize the SkinWeightProfilesBuffers.
	 */
	UE_API void CopyMutableSkinWeightProfilesBuffers(
		FSkeletalMeshLODRenderData& LODResource,
		USkeletalMesh& Owner,
		int32 LODIndex,
		const FMesh* InMutableMesh
	);

	/**
	 * Reconstruct the final Morph Targets using the mesh compressed morphs.
	 * @param Mesh Mesh containing the compressed data.
	 * @param OutMorphTargets Resulting Morph Targets LOD models filtered by usage.
	 * @param UsageFilter Usage filter applied to the OutMorphTargets.
	 */
	UE_API void ReconstructMorphTargetsFromMeshCompressedData(const FMesh& Mesh, TArray<FMorphTargetLODModel>& OutMorphTargets, EMorphUsageFlags UsageFilter);

#if !WITH_EDITOR
	UE_API void ReconstructMorphTargetsFromMeshCompressedData(const FMesh& Mesh, TArray<FMorphTargetCompressedLODModel>& OutMorphTargets, EMorphUsageFlags UsageFilter);
#endif

	UE_API void MorphTargetVertexInfoBuffers(
		FSkeletalMeshLODRenderData& LODResource,
		const USkeletalMesh& Owner,
		const FMesh& MutableMesh,
		int32 LODIndex,
		bool bGenerateCPUMorphTargets,
		TOptional<TConstArrayView<int32>> RenderToMutableSectionIndexMap = {});

	UE_API void ClothVertexBuffers(
		FSkeletalMeshLODRenderData& LODResource,
		const FMesh& MutableMesh,
		TOptional<TConstArrayView<int32>> RenderToMutableSectionIndexMap = {});

	/**
	 * Update SkeletalMeshLODRenderData buffers size.
	 * @param LODResource - LODRenderData to be updated.
	 */
	UE_API void UpdateSkeletalMeshLODRenderDataBuffersSize(FSkeletalMeshLODRenderData& LODResource);

	/** 
	 * Merge multiple meshes into one new mesh. Only the data required to build the final render data is merged.
	 * Note: Does not merge Skeleton data. */
	void MergeLODMeshesForConversion(FMesh* Result, TArray<TManagedPtr<const FMesh>>& Meshes);

	/** */
	UE_API bool InitSkeletalMeshLODRenderData(
		USkeletalMesh& SkeletalMesh,
		const FSkeletalMesh& InMutableMesh,
		const int32 LODIndex,
		bool bIsStreaming,
		bool& bOutMarkRenderStateDirty,
		const TConstArrayView<int32>& RenderToMutableSectionIndexMap);
	/**
	 * Gather the data required to build the final USkeletalMesh (active bones, bone maps and bone poses) from the meshes
	 * of the available LODs of the given SkeletalMesh and store it in its FSkeletalMeshInitialGenerationData.
	 * @param SkeletalMesh - SkeletalMesh whose InitialGenerationData will be filled. Previous data, if any, is discarded.
	 */
	UE_API void PrepareInitialGenerationData(FSkeletalMesh& SkeletalMesh);

	// SkinWeightProfiles
	UE_API void InitSkinWeightProfiles(
		USkeletalMesh& SkeletalMesh,
		FSkeletalMeshLODRenderData& LODResource,
		const FLOD& LOD,
		const int32 LODIndex,
		const int32 NumBoneInfluences,
		bool bUse16BitBoneIndex,
		bool bUse16BitBoneWeight,
		bool bIsDescriptor);

	void MeshMergeSkinWeightProfiles(
		FMesh& Result,
		const TArray<TManagedPtr<const FMesh>>& Meshes);
}
}

#undef UE_API