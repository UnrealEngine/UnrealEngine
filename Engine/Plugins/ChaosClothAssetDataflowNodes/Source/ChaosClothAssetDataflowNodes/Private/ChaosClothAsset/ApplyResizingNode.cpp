// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ApplyResizingNode.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothDataflowTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Engine/SkeletalMesh.h"
#include "MeshResizing/CustomRegionResizing.h"
#include "MeshDescription.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ApplyResizingNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetApplyResizingNode"

FChaosClothAssetApplyResizingNode::FChaosClothAssetApplyResizingNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosClothAssetSimulationBaseConfigNode(InParam, InGuid)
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
	RegisterInputConnection(&bSavePreResizedSimPosition3D)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
}

void FChaosClothAssetApplyResizingNode::EvaluateClothCollection(UE::Dataflow::FContext& Context, const TSharedRef<FManagedArrayCollection>& ClothCollection) const
{
	using namespace UE::Chaos::ClothAsset;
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
					const bool bHasInvalidSamples = InInterpolationData.SampleIndices.ContainsByPredicate(
						[TargetMeshDescription](const int32 SampleIndex)
							{
								return !TargetMeshDescription->IsVertexValid(SampleIndex);
							});
					if (bHasInvalidSamples)
					{
						Context.Warning(
							FText::Format(LOCTEXT("InvalidSampleIndicesDetails", "The interpolation data does not match the vertices of the target skeletal mesh \"{0}\" LOD {1}. The source and target body meshes must share the same topology. Resizing was skipped."),
								FText::FromString(InTargetSKM->GetName()),
								InLODIndex),
							this);
					}
					else if (InInterpolationData.SampleIndices.Num())
					{
						const FMeshDescription* SourceMeshDescription = nullptr;  // Null when custom region resizing is skipped
						if (!GetValue(Context, &bSkipCustomRegionResizing) && ClothFacade.GetNumCustomResizingRegions() > 0)
						{
							if (TObjectPtr<const USkeletalMesh> InSourceSKM = GetValue(Context, &SourceSkeletalMesh))
							{
								SourceMeshDescription = InSourceSKM->IsValidLODIndex(InLODIndex) ? InSourceSKM->GetMeshDescription(InLODIndex) : nullptr;
								if (!SourceMeshDescription)
								{
									Context.Warning(
										FText::Format(LOCTEXT("MissingSourceMeshDescriptionDetails", "The source skeletal mesh \"{0}\" has no mesh description for LOD {1}. Custom region resizing was skipped."),
											FText::FromString(InSourceSKM->GetName()),
											InLODIndex),
										this);
								}
							}
						}
						if (!GetValue(Context, &bForceApplyToRenderMesh) && ClothFacade.HasValidSimulationData())
						{
							if (GetValue(Context, &bSavePreResizedSimPosition3D))
							{
								if (!ClothFacade.IsValid(EClothCollectionExtendedSchemas::Resizing))
								{
									ClothFacade.DefineSchema(EClothCollectionExtendedSchemas::Resizing);
								}
								TArrayView<FVector3f> PreResizedView = ClothFacade.GetPreResizedSimPosition3D();
								const TConstArrayView<FVector3f> SimPosView = ClothFacade.GetSimPosition3D();

								if (ensure(PreResizedView.Num() == SimPosView.Num()))
								{
									for (int32 i = 0; i < SimPosView.Num(); ++i)
									{
										PreResizedView[i] = SimPosView[i];
									}
								}
							}
							TArray<FMeshResizingCustomRegion> ResizingGroupData;
							if (SourceMeshDescription)
							{
								FClothDataflowTools::GenerateSimMeshResizingGroupData(ClothCollection, *SourceMeshDescription, ResizingGroupData);
							}

							UE::MeshResizing::FRBFInterpolation::DeformPoints(*TargetMeshDescription, InInterpolationData, ClothFacade.GetSimPosition3D(), ClothFacade.GetSimNormal());

							if (!ResizingGroupData.IsEmpty())
							{
								FClothDataflowTools::ApplySimGroupResizing(ClothCollection, *TargetMeshDescription, InInterpolationData, ResizingGroupData);
							}
						}
						else if (ClothFacade.HasValidRenderData())
						{
							TArray<FMeshResizingCustomRegion> ResizingGroupData;
							if (SourceMeshDescription)
							{
								FClothDataflowTools::GenerateRenderMeshResizingGroupData(ClothCollection, *SourceMeshDescription, ResizingGroupData);
							}

							UE::MeshResizing::FRBFInterpolation::DeformPoints(*TargetMeshDescription, InInterpolationData, ClothFacade.GetRenderPosition(), ClothFacade.GetRenderNormal(), ClothFacade.GetRenderTangentU(), ClothFacade.GetRenderTangentV());

							if (!ResizingGroupData.IsEmpty())
							{
								FClothDataflowTools::ApplyRenderGroupResizing(ClothCollection, *TargetMeshDescription, InInterpolationData, ResizingGroupData);
							}
						}
					}
				}
			}
			else
			{
				Context.Warning(
					FText::Format(LOCTEXT("MissingTargetMeshDescriptionDetails", "The target skeletal mesh \"{0}\" has no mesh description for LOD {1}. Resizing was skipped."),
						FText::FromString(InTargetSKM->GetName()),
						InLODIndex),
					this);
			}
		}
	}
}

void FChaosClothAssetApplyResizingNode::AddProperties(FPropertyHelper& PropertyHelper) const
{
	PropertyHelper.SetPropertyBool(this, &bSavePreResizedSimPosition3D);
}
#undef LOCTEXT_NAMESPACE
