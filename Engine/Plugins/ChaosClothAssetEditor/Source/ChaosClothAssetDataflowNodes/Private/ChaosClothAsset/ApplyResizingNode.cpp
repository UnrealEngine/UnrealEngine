// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ApplyResizingNode.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Engine/SkeletalMesh.h"
#include "MeshResizing/CustomRegionResizing.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ApplyResizingNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetApplyResizingNode"

FChaosClothAssetApplyResizingNode::FChaosClothAssetApplyResizingNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
	RegisterInputConnection(&TargetSkeletalMesh);
	RegisterInputConnection(&InterpolationData);
	RegisterInputConnection(&SkeletalMeshLODIndex)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&bForceApplyToRenderMesh)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&SourceSkeletalMesh)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&bSkipCustomRegionResizing)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
}

void FChaosClothAssetApplyResizingNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;
		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
		FCollectionClothFacade ClothFacade(ClothCollection);
		if (ClothFacade.IsValid())
		{
			if (TObjectPtr<const USkeletalMesh> InTargetSKM = GetValue(Context, &TargetSkeletalMesh))
			{
				const int32 InLODIndex = GetValue(Context, &SkeletalMeshLODIndex);
				if (InTargetSKM->IsValidLODIndex(InLODIndex) && InTargetSKM->HasMeshDescription(InLODIndex))
				{
					if (const FMeshDescription* const TargetMeshDescription = InTargetSKM->GetMeshDescription(InLODIndex))
					{
						const FMeshResizingRBFInterpolationData& InInterpolationData = GetValue(Context, &InterpolationData);
						if (InInterpolationData.SampleIndices.Num())
						{
							if (!GetValue(Context, &bForceApplyToRenderMesh) && ClothFacade.HasValidSimulationData())
							{
								TArray<FMeshResizingCustomRegion> ResizingGroupData;
								if (!GetValue(Context, &bSkipCustomRegionResizing))
								{
									if (TObjectPtr<const USkeletalMesh> InSourceSKM = GetValue(Context, &SourceSkeletalMesh))
									{
										if (const FMeshDescription* const SourceMeshDescription = InTargetSKM->GetMeshDescription(InLODIndex))
										{
											FClothGeometryTools::GenerateSimMeshResizingGroupData(ClothCollection, *SourceMeshDescription, ResizingGroupData);
										}
									}
								}

								UE::MeshResizing::FRBFInterpolation::DeformPoints(*TargetMeshDescription, InInterpolationData, ClothFacade.GetSimPosition3D(), ClothFacade.GetSimNormal());

								if (!ResizingGroupData.IsEmpty())
								{
									FClothGeometryTools::ApplySimGroupResizing(ClothCollection, *TargetMeshDescription, InInterpolationData, ResizingGroupData);
								}
							}
							else if (ClothFacade.HasValidRenderData())
							{
								TArray<FMeshResizingCustomRegion> ResizingGroupData;
								if (!GetValue(Context, &bSkipCustomRegionResizing))
								{
									if (TObjectPtr<const USkeletalMesh> InSourceSKM = GetValue(Context, &SourceSkeletalMesh))
									{
										if (const FMeshDescription* const SourceMeshDescription = InTargetSKM->GetMeshDescription(InLODIndex))
										{
											FClothGeometryTools::GenerateRenderMeshResizingGroupData(ClothCollection, *SourceMeshDescription, ResizingGroupData);
										}
									}
								}

								UE::MeshResizing::FRBFInterpolation::DeformPoints(*TargetMeshDescription, InInterpolationData, ClothFacade.GetRenderPosition(), ClothFacade.GetRenderNormal(), ClothFacade.GetRenderTangentU(), ClothFacade.GetRenderTangentV());

								if (!ResizingGroupData.IsEmpty())
								{
									FClothGeometryTools::ApplyRenderGroupResizing(ClothCollection, *TargetMeshDescription, InInterpolationData, ResizingGroupData);
								}
							}
						}
					}
				}
			}
		}

		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

#undef LOCTEXT_NAMESPACE
