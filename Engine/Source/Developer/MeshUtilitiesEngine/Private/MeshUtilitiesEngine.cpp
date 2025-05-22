// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshUtilitiesEngine.h"

#include "Engine/SkeletalMesh.h"
#include "GPUSkinPublicDefs.h"
#include "MeshUtilitiesCommon.h"
#include "Rendering/SkeletalMeshLODModel.h"
#include "Rendering/SkeletalMeshModel.h"

// Find the most dominant bone for each vertex
int32 GetDominantBoneIndex(FSoftSkinVertex* SoftVert)
{
	uint16 MaxWeightBone = 0;
	uint16 MaxWeightWeight = 0;
	for (int32 InfluenceIndex = 0; InfluenceIndex < MAX_TOTAL_INFLUENCES; InfluenceIndex++)
	{
		if (SoftVert->InfluenceWeights[InfluenceIndex] > MaxWeightWeight)
		{
			MaxWeightWeight = SoftVert->InfluenceWeights[InfluenceIndex];
			MaxWeightBone = SoftVert->InfluenceBones[InfluenceIndex];
		}
	}

	return MaxWeightBone;
}

void FMeshUtilitiesEngine::CalcBoneVertInfos(USkeletalMesh* SkeletalMesh, TArray<FBoneVertInfo>& Infos, bool bOnlyDominant, int32 SourceLodIndex)
{
	FSkeletalMeshModel* ImportedResource = SkeletalMesh->GetImportedModel();
	if (ImportedResource->LODModels.Num() == 0)
		return;
	
	//Find the source LOD index
	const int32 LodIndex = SkeletalMesh->IsValidLODIndex(SourceLodIndex) ? SourceLodIndex : 0;

	SkeletalMesh->CalculateInvRefMatrices();
	check(SkeletalMesh->GetRefSkeleton().GetRawBoneNum() == SkeletalMesh->GetRefBasesInvMatrix().Num());

	Infos.Empty();
	Infos.AddZeroed(SkeletalMesh->GetRefSkeleton().GetRawBoneNum());
	
	FSkeletalMeshLODModel* LODModel = &ImportedResource->LODModels[LodIndex];
	for (int32 SectionIndex = 0; SectionIndex < LODModel->Sections.Num(); SectionIndex++)
	{
		FSkelMeshSection& Section = LODModel->Sections[SectionIndex];
		for (int32 SectionVertexIndex = 0; SectionVertexIndex < Section.SoftVertices.Num(); SectionVertexIndex++)
		{
			FSoftSkinVertex* SoftVert = &Section.SoftVertices[SectionVertexIndex];

			if (bOnlyDominant)
			{
				int32 BoneIndex = Section.BoneMap[GetDominantBoneIndex(SoftVert)];

				FVector3f LocalPos = SkeletalMesh->GetRefBasesInvMatrix()[BoneIndex].TransformPosition(SoftVert->Position);
				Infos[BoneIndex].Positions.Add(LocalPos);

				FVector3f LocalNormal = SkeletalMesh->GetRefBasesInvMatrix()[BoneIndex].TransformVector(SoftVert->TangentZ);
				Infos[BoneIndex].Normals.Add(LocalNormal);
			}
			else
			{
				for (int32 InfluenceIndex = 0; InfluenceIndex < MAX_TOTAL_INFLUENCES; InfluenceIndex++)
				{
					if (SoftVert->InfluenceWeights[InfluenceIndex] > 0)
					{
						int32 BoneIndex = Section.BoneMap[SoftVert->InfluenceBones[InfluenceIndex]];
						
						FVector3f LocalPos = SkeletalMesh->GetRefBasesInvMatrix()[BoneIndex].TransformPosition(SoftVert->Position);
						Infos[BoneIndex].Positions.Add(LocalPos);

						FVector3f LocalNormal = SkeletalMesh->GetRefBasesInvMatrix()[BoneIndex].TransformVector(SoftVert->TangentZ);
						Infos[BoneIndex].Normals.Add(LocalNormal);
					}
				}
			}
		}
	}
}
