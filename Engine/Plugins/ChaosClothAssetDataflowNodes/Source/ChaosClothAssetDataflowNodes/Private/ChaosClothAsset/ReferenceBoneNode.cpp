// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
				// Validate the chosen bone names
				const FSoftObjectPath& SkeletalMeshPathName = ClothFacade.GetSkeletalMeshSoftObjectPathName();
				const USkeletalMesh* const SkeletalMesh = Cast<USkeletalMesh>(SkeletalMeshPathName.ResolveObject());  // ResolveObject avoids a synchronous load so evaluation stays thread-safe
				auto ValidateBoneName = [this, &Context, Out, SkeletalMesh](FName BoneName)
				{
					if (SkeletalMesh && !BoneName.IsNone() && SkeletalMesh->GetRefSkeleton().FindRawBoneIndex(BoneName) == INDEX_NONE)
					{
						Context.Warning(FText::Format(
							LOCTEXT("InvalidReferenceBoneName",
								"The bone [{0}] could not be verified in the input Cloth Collection skeleton. "
								"If a reference bone assigned to the Cloth Collection doesn't exist, the simulation falls back to the default reference bone."),
							FText::FromName(BoneName)), this, Out);
					}
				};
				const FName RotationReferenceBoneName = bUseSeparateRotationReferenceBone ? RotationReferenceBone.Name : NAME_None;
				ValidateBoneName(ReferenceBone.Name);
				ValidateBoneName(RotationReferenceBoneName);

				// Keep setting non-existent reference bones in case the skeleton is added afterwards
				ClothFacade.SetReferenceBoneName(ReferenceBone.Name);
				ClothFacade.SetRotationReferenceBoneName(RotationReferenceBoneName);
			}
			else if (!ReferenceBone.Name.IsNone() || (bUseSeparateRotationReferenceBone && !RotationReferenceBone.Name.IsNone()))
			{
				Context.Warning(FText::Format(
					LOCTEXT("InvalidClothCollection",
						"The bone [{0}] could not be verified because the input Cloth Collection has no valid simulation data. "
						"If a reference bone assigned to the Cloth Collection doesn't exist, the simulation falls back to the default reference bone."),
					FText::FromName(ReferenceBone.Name.IsNone() ? RotationReferenceBone.Name : ReferenceBone.Name)), this, Out);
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
