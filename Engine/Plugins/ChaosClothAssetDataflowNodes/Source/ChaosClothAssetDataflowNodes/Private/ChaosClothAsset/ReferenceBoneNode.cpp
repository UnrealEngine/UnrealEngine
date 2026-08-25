// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ReferenceBoneNode.h"
#include "ChaosClothAsset/ClothEngineTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "Engine/SkeletalMesh.h"
#include "ReferenceSkeleton.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ReferenceBoneNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetReferenceBoneNode"


FChaosClothAssetReferenceBoneNode::FChaosClothAssetReferenceBoneNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
	, CalculateDefaultReferenceBone(FDataflowFunctionProperty::FDelegate::CreateRaw(this, &FChaosClothAssetReferenceBoneNode::OnCalculateDefaultReferenceBone))
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);
}

void FChaosClothAssetReferenceBoneNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		using namespace UE::Chaos::ClothAsset;
		// Evaluate in collection
		FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
		const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
		// Always check for a valid cloth collection/facade/sim mesh to avoid processing non cloth collections or pure render mesh cloth assets
		FCollectionClothFacade ClothFacade(ClothCollection);

		// Check that the specified bone is valid
		if (ClothFacade.IsValid())
		{
			if (ClothFacade.HasValidData())
			{
				if (!ReferenceBone.Name.IsNone())
				{
					// Validate the chosen bone name
					const FSoftObjectPath& SkeletalMeshPathName = ClothFacade.GetSkeletalMeshSoftObjectPathName();
					if (const USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(SkeletalMeshPathName.ResolveObject()))  // ResolveObject avoids a synchronous load so evaluation stays thread-safe
					{
						const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
						if (RefSkeleton.FindRawBoneIndex(ReferenceBone.Name) == INDEX_NONE)
						{
							Context.Warning(FText::Format(
								LOCTEXT("InvalidReferenceBoneName",
									"The bone [{0}] could not be verified in the input Cloth Collection skeleton. "
									"If the reference bone assigned to the Cloth Collection doesn't exist, the simulation falls back to the default reference bone."),
								FText::FromName(ReferenceBone.Name)), this, Out);
						}
					}
				}
				ClothFacade.SetReferenceBoneName(ReferenceBone.Name);  // Keep setting a non-existent reference bone in case the skeleton is added afterwards
			}
			else if (!ReferenceBone.Name.IsNone())
			{
				Context.Warning(FText::Format(
					LOCTEXT("InvalidClothCollection",
						"The bone [{0}] could not be verified because the input Cloth Collection has no valid simulation data. "
						"If the reference bone assigned to the Cloth Collection doesn't exist, the simulation falls back to the default reference bone."),
					FText::FromName(ReferenceBone.Name)), this, Out);
			}
		}
		SetValue(Context, MoveTemp(*ClothCollection), &Collection);
	}
}

void FChaosClothAssetReferenceBoneNode::OnCalculateDefaultReferenceBone(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;

	ReferenceBone.Name = NAME_None;

	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

	FCollectionClothConstFacade ClothFacade(ClothCollection);

	const FSoftObjectPath& SkeletalMeshPathName = ClothFacade.GetSkeletalMeshSoftObjectPathName();
	if (const USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(SkeletalMeshPathName.TryLoad()))
	{
		const FReferenceSkeleton& RefSkeleton = SkeletalMesh->GetRefSkeleton();
		const int32 ReferenceBoneIndex = FClothEngineTools::CalculateReferenceBoneIndex(ClothCollection, RefSkeleton);
		if (RefSkeleton.GetRawRefBoneInfo().IsValidIndex(ReferenceBoneIndex))
		{
			ReferenceBone.Name = RefSkeleton.GetRawRefBoneInfo()[ReferenceBoneIndex].Name;
		}
	}
}

#undef LOCTEXT_NAMESPACE
