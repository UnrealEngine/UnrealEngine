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
		
		UE::Groom::FGroomGuidesFacade CurvesFacade(GroomCollection);

		if(CurvesFacade.IsValid())
		{
			const USkeletalMesh* LocalSkelmesh = SkeletalMesh;
			if (!LocalSkelmesh)
			{
				if (const UE::Dataflow::FEngineContext* EngineContext = Context.AsType<UE::Dataflow::FEngineContext>())
				{
					if(UGroomAsset* GroomAsset = Cast<UGroomAsset>(EngineContext->Owner))
					{
						LocalSkelmesh = GroomAsset->GetDataflowSettings().GetSkeletalMesh();
					}
				}
			}
			if(LocalSkelmesh && LocalSkelmesh->IsValidLODIndex(LODIndex))
			{
				TMap<FName, FBoneIndexType> TargetBoneToIndex;
				TargetBoneToIndex.Reserve(LocalSkelmesh->GetRefSkeleton().GetRawBoneNum());
				for (int32 BoneIdx = 0; BoneIdx < LocalSkelmesh->GetRefSkeleton().GetRawBoneNum(); ++BoneIdx)
				{
					TargetBoneToIndex.Add(LocalSkelmesh->GetRefSkeleton().GetRawRefBoneInfo()[BoneIdx].Name, BoneIdx);
				}
				
				UE::Geometry::FDynamicMesh3 DynamicMesh;
				if (UE::Groom::Private::SkeletalMeshToDynamicMesh(LocalSkelmesh, LODIndex, DynamicMesh))
				{
					MeshTransforms::ApplyTransform(DynamicMesh, RelativeTransform, true);

					UE::Geometry::FTransferBoneWeights TransferBoneWeights(&DynamicMesh, FSkeletalMeshAttributes::DefaultSkinWeightProfileName);
					TransferBoneWeights.bUseParallel = true;
					TransferBoneWeights.MaxNumInfluences = 4;
					TransferBoneWeights.TransferMethod = UE::Geometry::FTransferBoneWeights::ETransferBoneWeightsMethod::ClosestPointOnSurface;

					if (TransferBoneWeights.Validate() == UE::Geometry::EOperationValidationResult::Ok)
					{
						ParallelFor(CurvesFacade.GetNumPoints(), [&TransferBoneWeights, &TargetBoneToIndex, &CurvesFacade](int32 PointIndex)
						{
							TArray<int32> BoneIndices;
							TArray<float> BoneWeights;
							TransferBoneWeights.TransferWeightsToPoint(BoneIndices, BoneWeights,
								CurvesFacade.GetPointRestPositions()[PointIndex],&TargetBoneToIndex);

							CurvesFacade.SetPointBoneIndices(PointIndex, BoneIndices);
							CurvesFacade.SetPointBoneWeights(PointIndex, BoneWeights);

						}, TransferBoneWeights.bUseParallel  ? EParallelForFlags::None : EParallelForFlags::ForceSingleThread);
					}
				}
			}
		}
		
		SetValue(Context, MoveTemp(GroomCollection), &Collection);
	}
}

