// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkeletalMeshMergeUtils.h"

#include "Dataflow/DataflowNode.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetCommon.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

namespace DataflowSkeletonNodes
{
	void PopulateImportedModelFromSources(UE::Dataflow::FContext& Context, const FDataflowNode* Node, const FDataflowOutput* Out, USkeletalMesh* OutMesh, const TArray<USkeletalMesh*>& Sources)
	{
#if WITH_EDITOR
		if (!OutMesh)
		{
			return;
		}
		FSkeletalMeshModel* OutModel = OutMesh->GetImportedModel();
		if (!OutModel)
		{
			return;
		}

		const int32 NumLODs = OutMesh->GetLODNum();
		if (NumLODs <= 0)
		{
			Context.Warning(TEXT("PopulateImportedModelFromSources: OutMesh has 0 LODs - nothing to populate."), Node, Out);
			return;
		}

		// Wipe whatever was there (FSkeletalMeshMerge leaves it empty, but be defensive
		// in case a caller re-runs evaluation).
		OutModel->LODModels.Empty(NumLODs);

		const TArray<FSkeletalMaterial>& MergedMats = OutMesh->GetMaterials();

		for (int32 LODIdx = 0; LODIdx < NumLODs; ++LODIdx)
		{
			FSkeletalMeshLODModel* OutLODPtr = new FSkeletalMeshLODModel();
			OutModel->LODModels.Add(OutLODPtr);
			FSkeletalMeshLODModel& OutLOD = *OutLODPtr;

			uint32 GlobalVertOffset = 0;
			uint32 GlobalIndexOffset = 0;
			uint32 NumTexCoordsMax = 1;

			for (USkeletalMesh* Src : Sources)
			{
				if (!Src)
				{
					continue;
				}
				const FSkeletalMeshModel* SrcModel = Src->GetImportedModel();
				if (!SrcModel || !SrcModel->LODModels.IsValidIndex(LODIdx))
				{
					continue;
				}
				const FSkeletalMeshLODModel& SrcLOD = SrcModel->LODModels[LODIdx];

				NumTexCoordsMax = FMath::Max(NumTexCoordsMax, SrcLOD.NumTexCoords);

				const TArray<FSkeletalMaterial>& SrcMats = Src->GetMaterials();

				// Copy sections with offsets + material remap.
				for (const FSkelMeshSection& SrcSec : SrcLOD.Sections)
				{
					FSkelMeshSection NewSec = SrcSec;  // FSkelMeshSection is copy-assignable
					NewSec.BaseVertexIndex = SrcSec.BaseVertexIndex + GlobalVertOffset;
					NewSec.BaseIndex       = SrcSec.BaseIndex + GlobalIndexOffset;
					// BoneMap, RequiredBones, ActiveBoneIndices already retargeted by caller.

					if (SrcMats.IsValidIndex(SrcSec.MaterialIndex))
					{
						UMaterialInterface* SrcMatInterface = SrcMats[SrcSec.MaterialIndex].MaterialInterface;
						const int32 MergedIdx = MergedMats.IndexOfByPredicate(
							[SrcMatInterface](const FSkeletalMaterial& M)
							{
								return M.MaterialInterface == SrcMatInterface;
							});
						if (MergedIdx != INDEX_NONE)
						{
							NewSec.MaterialIndex = static_cast<uint16>(MergedIdx);
						}
					}

					OutLOD.Sections.Add(MoveTemp(NewSec));
				}

				// Concatenate IndexBuffer with vertex offset.
				OutLOD.IndexBuffer.Reserve(OutLOD.IndexBuffer.Num() + SrcLOD.IndexBuffer.Num());
				for (const uint32 Idx : SrcLOD.IndexBuffer)
				{
					OutLOD.IndexBuffer.Add(Idx + GlobalVertOffset);
				}

				// Union bone-index arrays (already retargeted to OutMesh ref-skeleton).
				for (const FBoneIndexType B : SrcLOD.RequiredBones)
				{
					OutLOD.RequiredBones.AddUnique(B);
				}
				for (const FBoneIndexType B : SrcLOD.ActiveBoneIndices)
				{
					OutLOD.ActiveBoneIndices.AddUnique(B);
				}

				GlobalVertOffset  += SrcLOD.NumVertices;
				GlobalIndexOffset += SrcLOD.IndexBuffer.Num();
			}

			OutLOD.NumVertices  = GlobalVertOffset;
			OutLOD.NumTexCoords = NumTexCoordsMax;
			OutLOD.RequiredBones.Sort();
			OutLOD.ActiveBoneIndices.Sort();

			// Sequential MeshToImportVertexMap so morph-target / weight-profile lookups
			// have a valid (identity) mapping if anything walks it.
			OutLOD.MeshToImportVertexMap.SetNumUninitialized(GlobalVertOffset);
			for (uint32 VertexIndex = 0; VertexIndex < GlobalVertOffset; ++VertexIndex)
			{
				OutLOD.MeshToImportVertexMap[VertexIndex] = static_cast<int32>(VertexIndex);
			}
			OutLOD.MaxImportVertex = static_cast<int32>(GlobalVertOffset) - 1;

			// Populate UserSectionsData (needed for editor section UI to function).
			OutLOD.SyncronizeUserSectionsDataArray();

			Context.Info(FString::Printf(TEXT("PopulateImportedModelFromSources: LOD %d - %d sections, %u verts, %d indices."),
				LODIdx, OutLOD.Sections.Num(), OutLOD.NumVertices, OutLOD.IndexBuffer.Num()), Node, Out);
		}
#endif // WITH_EDITOR
	}
}
