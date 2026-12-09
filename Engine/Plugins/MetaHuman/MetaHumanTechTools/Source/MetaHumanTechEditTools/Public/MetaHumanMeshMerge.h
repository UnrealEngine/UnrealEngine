// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/NotNull.h"
#include "SkelMeshDNAUtils.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MeshTypes.h"

class USkeletalMesh;

#define UE_API METAHUMANTECHEDITTOOLS_API

namespace UE::MetaHuman
{
	// A mapping from vertices in the face and body meshes to the corresponding verts in the merged
	// mesh.
	//
	// This allows the merged mesh to be quickly updated if the face or body has been changed in a
	// way that doesn't affect topology, e.g. only vertex positions or normals have changed.
	struct FMergedMeshMapping
	{
		struct FLODVertexMap
		{
			bool IsValid() const
			{
				return MergedMeshLODIndex != INDEX_NONE && !OriginalMeshToMergedMesh.IsEmpty();
			}

			// For each vertex in the separate mesh (e.g. the face or body by itself), this
			// contains the ID of the vertex in the merged mesh. Unmapped vertices are INDEX_NONE.
			//
			// The merge requests the original vertex order, so the merged dynamic mesh vertex indices written here
			// match the merged mesh description vertex IDs used to read the map back.
			TArray<FVertexID> OriginalMeshToMergedMesh;

			int32 MergedMeshLODIndex = INDEX_NONE;
		};

		struct FVertexMap
		{
			TArray<FLODVertexMap> OriginalLODVertexMap;
		};

		FVertexMap BodyVertexMap;
		FVertexMap FaceVertexMap;

		bool InitFromBodyFaceLODPairing(TConstArrayView<TPair<int32, int32>> BodyFaceLODPairing, int32 NumOriginalBodyLODs, int32 NumOriginalFaceLODs)
		{
			BodyVertexMap.OriginalLODVertexMap.Empty(NumOriginalBodyLODs);
			BodyVertexMap.OriginalLODVertexMap.AddDefaulted(NumOriginalBodyLODs);

			FaceVertexMap.OriginalLODVertexMap.Empty(NumOriginalFaceLODs);
			FaceVertexMap.OriginalLODVertexMap.AddDefaulted(NumOriginalFaceLODs);

			int32 MergedMeshLODIndex = 0;
			for (const TPair<int32, int32>& Pair : BodyFaceLODPairing)
			{
				if (!ensure(BodyVertexMap.OriginalLODVertexMap.IsValidIndex(Pair.Key))
					|| !ensure(FaceVertexMap.OriginalLODVertexMap.IsValidIndex(Pair.Value)))
				{
					BodyVertexMap.OriginalLODVertexMap.Reset();
					FaceVertexMap.OriginalLODVertexMap.Reset();
					return false;
				}

				BodyVertexMap.OriginalLODVertexMap[Pair.Key].MergedMeshLODIndex = MergedMeshLODIndex;
				FaceVertexMap.OriginalLODVertexMap[Pair.Value].MergedMeshLODIndex = MergedMeshLODIndex;

				MergedMeshLODIndex++;
			}

			return true;
		}
	};
}

/**
 * Helpers to build a single "merged" skeletal mesh out of a MetaHuman head + body pair.
 *
 * Extracted from FMetaHumanCharacterEditorBuild so both the MHC editor subsystem and the
 * asset-generation engine can share the implementation without introducing a cyclic
 * module dependency.
 */
struct FMetaHumanCharacterMeshMerge
{
	/**
	 * Merges body and face skeletal meshes. Resulting mesh will have only joints from the
	 * body and skin weights from the face will be transferred to the body joints.
	 *
	 * Resulting mesh will be a standalone asset created on disk.
	 *
	 * Returns nullptr on failure, including when ELodUpdateOption::LOD0AndLOD1Only is requested because it is not supported.
	 */
	UE_API static USkeletalMesh* MergeHeadAndBody_CreateAsset(
		TNotNull<class USkeletalMesh*> InFaceMesh,
		TNotNull<class USkeletalMesh*> InBodyMesh,
		const FString& InAssetPathAndName,
		ELodUpdateOption InLodUpdateOption = ELodUpdateOption::All,
		UE::MetaHuman::FMergedMeshMapping* OutMeshMapping = nullptr);

	/**
	 * Merges body and face skeletal meshes. Resulting mesh will have only joints from the
	 * body and skin weights from the face will be transferred to the body joints.
	 *
	 * Resulting mesh is a transient object on the given outer and is intentionally incomplete: no render data
	 * is created or submitted.
	 *
	 * Returns nullptr on failure, including when ELodUpdateOption::LOD0AndLOD1Only is requested because it is not supported.
	 */
	UE_API static USkeletalMesh* MergeHeadAndBody_CreateTransient(
		TNotNull<USkeletalMesh*> InFaceMesh,
		TNotNull<USkeletalMesh*> InBodyMesh,
		TNotNull<UObject*> InOuter,
		ELodUpdateOption InLodUpdateOption = ELodUpdateOption::All,
		UE::MetaHuman::FMergedMeshMapping* OutMeshMapping = nullptr);
};

#undef UE_API
