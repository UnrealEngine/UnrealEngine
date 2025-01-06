// Copyright Epic Games, Inc. All Rights Reserved.

#include "BuildGuidesSkinningNode.h"
#include "GroomCollectionFacades.h"
#include "MeshDescriptionToDynamicMesh.h"
#include "SkeletalMeshAttributes.h"
#include "SkeletalMeshLODRenderDataToDynamicMesh.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "DynamicMesh/MeshTransforms.h"
#include "Operations/TransferBoneWeights.h"
#include "Rendering/SkeletalMeshRenderData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(BuildGuidesSkinningNode)

namespace UE::Groom::Private
{
	FORCEINLINE bool SkeletalMeshToDynamicMesh(const USkeletalMesh* SkeletalMesh, const int32 LodIndex, UE::Geometry::FDynamicMesh3& ToDynamicMesh)
	{
		if (SkeletalMesh->HasMeshDescription(LodIndex))
		{
			const FMeshDescription* SourceMesh = SkeletalMesh->GetMeshDescription(LodIndex);
			if (!SourceMesh)
			{
				return false;
			}

			FMeshDescriptionToDynamicMesh Converter;
			Converter.Convert(SourceMesh, ToDynamicMesh);
		}
		else
		{
			const FSkeletalMeshRenderData* RenderData = SkeletalMesh->GetResourceForRendering();
			if (!RenderData)
			{
				return false;
			}

			if (!RenderData->LODRenderData.IsValidIndex(LodIndex))
			{
				return false;
			}

			const FSkeletalMeshLODRenderData* SkeletalMeshLODRenderData = &(RenderData->LODRenderData[LodIndex]);

			UE::Geometry::FSkeletalMeshLODRenderDataToDynamicMesh::ConversionOptions ConversionOptions;
			ConversionOptions.bWantUVs = false;
			ConversionOptions.bWantVertexColors = false;
			ConversionOptions.bWantMaterialIDs = false;
			ConversionOptions.bWantSkinWeights = true;

			UE::Geometry::FSkeletalMeshLODRenderDataToDynamicMesh::Convert(SkeletalMeshLODRenderData, SkeletalMesh->GetRefSkeleton(), ConversionOptions, ToDynamicMesh);
		}

		return true;
	}
}

void FBuildGuidesSkinningDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		FManagedArrayCollection GroomCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		
		UE::Groom::FGroomGuidesFacade GuidesFacade(GroomCollection);

		if(GuidesFacade.IsValid())
		{
			TManagedArray<TObjectPtr<UObject>>& ObjectSkeletalMeshes =
				GroomCollection.AddAttribute<TObjectPtr<UObject>>(UE::Groom::FGroomGuidesFacade::ObjectSkeletalMeshesAttribute, UE::Groom::FGroomGuidesFacade::ObjectsGroup);

			TManagedArray<int32>& ObjectMeshLODs =
				GroomCollection.AddAttribute<int32>(UE::Groom::FGroomGuidesFacade::ObjectMeshLODsAttribute, UE::Groom::FGroomGuidesFacade::ObjectsGroup);
			
			if(GroupIndex == INDEX_NONE)
			{
				for(int32 LocalIndex = 0; LocalIndex < ObjectSkeletalMeshes.Num(); ++LocalIndex)
				{
					ObjectSkeletalMeshes[LocalIndex] = SkeletalMesh;
					ObjectMeshLODs[LocalIndex] = LODIndex;
				}
			}
			else if(ObjectSkeletalMeshes.IsValidIndex(GroupIndex) && ObjectMeshLODs.IsValidIndex(GroupIndex))
			{
				ObjectSkeletalMeshes[GroupIndex] = SkeletalMesh;
				ObjectMeshLODs[GroupIndex] = LODIndex;
			}
			if(SkeletalMesh && SkeletalMesh->IsValidLODIndex(LODIndex))
			{
				TMap<FName, FBoneIndexType> TargetBoneToIndex;
				TargetBoneToIndex.Reserve(SkeletalMesh->GetRefSkeleton().GetRawBoneNum());
				for (int32 BoneIdx = 0; BoneIdx < SkeletalMesh->GetRefSkeleton().GetRawBoneNum(); ++BoneIdx)
				{
					TargetBoneToIndex.Add(SkeletalMesh->GetRefSkeleton().GetRawRefBoneInfo()[BoneIdx].Name, BoneIdx);
				}
				UE::Geometry::FDynamicMesh3 DynamicMesh;
				if (UE::Groom::Private::SkeletalMeshToDynamicMesh(SkeletalMesh, LODIndex, DynamicMesh))
				{
					MeshTransforms::ApplyTransform(DynamicMesh, RelativeTransform, true);

					UE::Geometry::FTransferBoneWeights TransferBoneWeights(&DynamicMesh, FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
					TransferBoneWeights.bUseParallel = true;
					TransferBoneWeights.MaxNumInfluences = 4;
					TransferBoneWeights.TransferMethod = UE::Geometry::FTransferBoneWeights::ETransferBoneWeightsMethod::ClosestPointOnSurface;

					if (TransferBoneWeights.Validate() == UE::Geometry::EOperationValidationResult::Ok)
					{
						const int32 LocalIndex = GroupIndex;
						ParallelFor(GuidesFacade.GetNumPoints(), [&TransferBoneWeights, &TargetBoneToIndex, &GuidesFacade, LocalIndex](int32 PointIndex)
						{
							const int32 CurveIndex = GuidesFacade.GetPointCurveIndices()[PointIndex];
							const int32 ObjectIndex = GuidesFacade.GetCurveObjectIndices()[CurveIndex];

							if(LocalIndex == INDEX_NONE || ObjectIndex == LocalIndex)
							{
								TArray<int32> BoneIndices;
								TArray<float> BoneWeights;
								TransferBoneWeights.TransferWeightsToPoint(BoneIndices, BoneWeights,
									GuidesFacade.GetPointRestPositions()[PointIndex],&TargetBoneToIndex);

								FIntVector4 PointBoneIndices(INDEX_NONE);
								FVector4f PointBoneWeights(0.0f);

								for(int32 BoneIdx = 0; BoneIdx < BoneIndices.Num(); ++BoneIdx)
								{
									PointBoneIndices[BoneIdx] = BoneIndices[BoneIdx];
									PointBoneWeights[BoneIdx] = BoneWeights[BoneIdx];
								}
								GuidesFacade.SetPointBoneIndices(PointIndex, PointBoneIndices);
								GuidesFacade.SetPointBoneWeights(PointIndex, PointBoneWeights);
							}

						}, TransferBoneWeights.bUseParallel  ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
					}
				}
			}
		}
		
		SetValue(Context, MoveTemp(GroomCollection), &Collection);
	}
}

