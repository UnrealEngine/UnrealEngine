// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/Outfit.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothAsset.h"
#include "ChaosClothAsset/ClothSimulationModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(Outfit)

namespace UE::Chaos::ClothAsset::Private
{
	// Merge bone to a new skeleton and return its new index in the new skeleton
	// returns INDEX_NONE oif the parent don't match
	static int32 MergeBoneToSkeleton(const int32 BoneIndex, const FReferenceSkeleton& InSkeleton, FReferenceSkeleton& InOutSkeleton)
	{
		// Check if it exists in the new skeleton with the same parent
		const FName BoneName = InSkeleton.GetBoneName(BoneIndex);
		const int32 ParentBoneIndex = InSkeleton.GetParentIndex(BoneIndex);
		const int32 ExistingBoneIndex = InOutSkeleton.FindBoneIndex(BoneName);
		if (ExistingBoneIndex != INDEX_NONE)  // Already exists, update bone map
		{
			// Check if the parents matches
			const int32 ExistingParentBoneIndex = InOutSkeleton.GetParentIndex(ExistingBoneIndex);
			if (!ensureMsgf((ParentBoneIndex == INDEX_NONE && ExistingParentBoneIndex == INDEX_NONE) ||
				(InSkeleton.GetBoneName(ParentBoneIndex) == InOutSkeleton.GetBoneName(ExistingParentBoneIndex)),
				TEXT("Bone parent must match")))
			{
				// TODO Better error management than ensure
			}
			// TODO: Warn if the refposes don't match

			// Update the bone map
			return ExistingBoneIndex;
		}
		else  // Doesn't already exists, add the bone
		{
			// Find its parent in the new skeleton
			const FName ParentBoneName = InSkeleton.GetBoneName(ParentBoneIndex);
			const int32 ExistingParentBoneIndex = InOutSkeleton.FindBoneIndex(ParentBoneName);
			checkf(ParentBoneIndex == INDEX_NONE || ExistingParentBoneIndex != INDEX_NONE, TEXT("Either root or a valid parent should exist at this point."));
			FReferenceSkeletonModifier ReferenceSkeletonModifier(InOutSkeleton, nullptr);

			FMeshBoneInfo MeshBoneInfo;
#if WITH_EDITORONLY_DATA
			MeshBoneInfo.ExportName = BoneName.ToString();
#endif
			MeshBoneInfo.Name = BoneName;
			MeshBoneInfo.ParentIndex = ExistingParentBoneIndex;
			ReferenceSkeletonModifier.Add(MeshBoneInfo, InSkeleton.GetRefBonePose()[BoneIndex]);

			// Update the bone map
			return ReferenceSkeletonModifier.FindBoneIndex(BoneName);
		}
	}

	static void MergeSkeletons(const FReferenceSkeleton& InSkeleton, FReferenceSkeleton& InOutSkeleton, TArray<int32>& OutBoneMap)
	{
		const int32 NumBones = InSkeleton.GetNum();

		OutBoneMap.SetNumZeroed(NumBones);

		TBitArray BonesToProcess(true, NumBones);

		for (;;)
		{
			// Find the first unprocessed bone
			int32 BoneIndex = BonesToProcess.Find(true);
			if (BoneIndex == INDEX_NONE)
			{
				break;
			}

			// Replace by its parent in case they're not already processed (this assumes the bones aren't sorted to be on the safe side)
			for (int32 ParentBoneIndex = InSkeleton.GetParentIndex(BoneIndex);
				ParentBoneIndex != INDEX_NONE && BonesToProcess[ParentBoneIndex];
				ParentBoneIndex = InSkeleton.GetParentIndex(ParentBoneIndex))
			{
				BoneIndex = ParentBoneIndex;
			}

			// Merge the bone
			const int32 NewBoneIndex = MergeBoneToSkeleton(BoneIndex, InSkeleton, InOutSkeleton);
			OutBoneMap[BoneIndex] = NewBoneIndex;

			// Marked it as processed
			BonesToProcess[BoneIndex] = false;
		}
	}
}  // namespace UE::Chaos::ClothAsset::Private

FChaosOutfitPiece::FChaosOutfitPiece()
	: ClothSimulationModel(MakeShared<FChaosClothSimulationModel>())
{
}

FChaosOutfitPiece::~FChaosOutfitPiece() = default;

FChaosOutfitPiece::FChaosOutfitPiece(const UChaosClothAssetBase& ClothAssetBase, int32 ModelIndex)
	: Name(ClothAssetBase.GetClothSimulationModelName(ModelIndex))
	, PhysicsAsset(ClothAssetBase.GetPhysicsAssetForModel(ModelIndex))
	, ClothSimulationModel(MakeShared<FChaosClothSimulationModel>(*ClothAssetBase.GetClothSimulationModel(ModelIndex)))  // Deep copy model from one TSharedRef to the other
{
	DeepCopyCollections(ClothAssetBase.GetCollections(ModelIndex));
}

FChaosOutfitPiece::FChaosOutfitPiece(const FChaosOutfitPiece& Other)
	: Name(Other.Name)
	, PhysicsAsset(Other.PhysicsAsset)
	, ClothSimulationModel(MakeShared<FChaosClothSimulationModel>(*Other.ClothSimulationModel))
{
	DeepCopyCollections(Other.Collections);
}

FChaosOutfitPiece::FChaosOutfitPiece(FChaosOutfitPiece&& Other)
	: Name(MoveTemp(Other.Name))
	, PhysicsAsset(MoveTemp(Other.PhysicsAsset))
	, ClothSimulationModel(MoveTemp(Other.ClothSimulationModel))
	, Collections(MoveTemp(Other.Collections))
{}

FChaosOutfitPiece& FChaosOutfitPiece::operator=(const FChaosOutfitPiece& Other)
{
	if (&Other != this)
	{
		Name = Other.Name;
		PhysicsAsset = Other.PhysicsAsset;
		*ClothSimulationModel = *Other.ClothSimulationModel;
		DeepCopyCollections(Other.Collections);
	}
	return *this;
}

FChaosOutfitPiece& FChaosOutfitPiece::operator=(FChaosOutfitPiece&& Other)
{
	if (&Other != this)
	{
		Name = MoveTemp(Other.Name);
		PhysicsAsset = MoveTemp(Other.PhysicsAsset);
		ClothSimulationModel = MoveTemp(Other.ClothSimulationModel);
		Collections = MoveTemp(Other.Collections);
	}
	return *this;
}

bool FChaosOutfitPiece::Serialize(FArchive& Ar)
{
	// Serialize what can be done with tagged properties
	{
		UScriptStruct* const Struct = FChaosOutfitPiece::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)this, Struct, nullptr);
	}
	// Custom serialize the model since TSharedRef can't be declared as UPROPERTY
	{
		UScriptStruct* const Struct = FChaosClothSimulationModel::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, (uint8*)&ClothSimulationModel.Get(), Struct, nullptr);
	}
	// Custom serialize the collections since TArray<TSharedRef> can't be declared as UPROPERTY
	int32 NumCollections = Collections.Num();
	Ar << NumCollections;

	if (Ar.IsLoading())
	{
		Collections.Reset(NumCollections);
		for (int32 Index = 0; Index < NumCollections; ++Index)
		{
			TSharedRef<FManagedArrayCollection> NewCollection = MakeShared<FManagedArrayCollection>();
			NewCollection->Serialize(Ar);
			Collections.Emplace(MoveTemp(NewCollection));
		}
	}
	else
	{
		for (int32 Index = 0; Index < NumCollections; ++Index)
		{
			ConstCastSharedRef<FManagedArrayCollection>(Collections[Index])->Serialize(Ar);
		}
	}
	return true;
}

void FChaosOutfitPiece::DeepCopyCollections(const TArray<TSharedRef<const FManagedArrayCollection>>& Other)
{
	Collections.Reserve(Other.Num());
	for (const TSharedRef<const FManagedArrayCollection>& Collection : Other)
	{
		Collections.Emplace(MakeShared<const FManagedArrayCollection>(*Collection));
	}
}

void FChaosOutfitPiece::RemapBoneIndices(const TArray<int32>& BoneMap)
{
	ClothSimulationModel->RemapBoneIndices(BoneMap);
}

UChaosOutfit::UChaosOutfit(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Create a default reference skeleton
	ReferenceSkeleton.Empty(1);
	FReferenceSkeletonModifier ReferenceSkeletonModifier(ReferenceSkeleton, nullptr);

	FMeshBoneInfo MeshBoneInfo;
	constexpr const TCHAR* RootName = TEXT("Root");
	MeshBoneInfo.ParentIndex = INDEX_NONE;
#if WITH_EDITORONLY_DATA
	MeshBoneInfo.ExportName = RootName;
#endif
	MeshBoneInfo.Name = FName(RootName);
	ReferenceSkeletonModifier.Add(MeshBoneInfo, FTransform::Identity);
}

UChaosOutfit::UChaosOutfit(FVTableHelper& Helper)
	: Super(Helper)
{
}

UChaosOutfit::~UChaosOutfit() = default;

void UChaosOutfit::Append(const UChaosOutfit& Other)
{
	TArray<int32> BoneMap;
	UE::Chaos::ClothAsset::Private::MergeSkeletons(Other.GetReferenceSkeleton(), ReferenceSkeleton, BoneMap);

	Pieces.Reserve(Pieces.Num() + Other.Pieces.Num());

	for (const FChaosOutfitPiece& Piece : Other.Pieces)
	{
		FChaosOutfitPiece& NewPiece = Pieces.Emplace_GetRef(Piece);
		NewPiece.RemapBoneIndices(BoneMap);
	}
}

void UChaosOutfit::Add(const UChaosClothAssetBase& ClothAssetBase)
{
	TArray<int32> BoneMap;
	UE::Chaos::ClothAsset::Private::MergeSkeletons(ClothAssetBase.GetRefSkeleton(), ReferenceSkeleton, BoneMap);

	Pieces.Reserve(Pieces.Num() + ClothAssetBase.GetNumClothSimulationModels());

	for (int32 ModelIndex = 0; ModelIndex < ClothAssetBase.GetNumClothSimulationModels(); ++ModelIndex)
	{
		FChaosOutfitPiece& NewPiece = Pieces.Emplace_GetRef(ClothAssetBase, ModelIndex);
		NewPiece.RemapBoneIndices(BoneMap);
	}
}

void UChaosOutfit::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);

	Ar << ReferenceSkeleton;
}
