// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ApplyResizingNode.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Engine/SkeletalMesh.h"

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
					if (const FMeshDescription* const MeshDescription = InTargetSKM->GetMeshDescription(InLODIndex))
					{
						const FMeshResizingRBFInterpolationData& InInterpolationData = GetValue(Context, &InterpolationData);
						if (InInterpolationData.SampleIndices.Num())
						{
							if (!GetValue(Context, &bForceApplyToRenderMesh) && ClothFacade.HasValidSimulationData())
							{
								UE::MeshResizing::FRBFInterpolation::DeformPoints(*MeshDescription, InInterpolationData, ClothFacade.GetSimPosition3D(), ClothFacade.GetSimNormal());
							}
							else if (ClothFacade.HasValidRenderData())
							{
								UE::MeshResizing::FRBFInterpolation::DeformPoints(*MeshDescription, InInterpolationData, ClothFacade.GetRenderPosition(), ClothFacade.GetRenderNormal(), ClothFacade.GetRenderTangentU(), ClothFacade.GetRenderTangentV());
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
