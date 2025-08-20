// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothEngineTools.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ClothTetherData.h"
#include "ReferenceSkeleton.h"

namespace UE::Chaos::ClothAsset
{

namespace Private
{
static void AppendTetherData(FCollectionClothFacade& ClothFacade, const FClothTetherData& TetherData)
{
	// Append new tethers
	TArrayView<TArray<int32>> TetherKinematicIndex = ClothFacade.GetTetherKinematicIndex();
	TArrayView<TArray<float>> TetherReferenceLength = ClothFacade.GetTetherReferenceLength();
	for (const TArray<TTuple<int32, int32, float>>& TetherBatch : TetherData.Tethers)
	{
		for (const TTuple<int32, int32, float>& Tether : TetherBatch)
		{
			// Tuple is Kinematic, Dynamic, RefLength
			const int32 DynamicIndex = Tether.Get<1>();
			TArray<int32>& KinematicIndex = TetherKinematicIndex[DynamicIndex];
			TArray<float>& ReferenceLength = TetherReferenceLength[DynamicIndex];
			check(KinematicIndex.Num() == ReferenceLength.Num());
			checkSlow(KinematicIndex.Find(Tether.Get<0>()) == INDEX_NONE);
			KinematicIndex.Add(Tether.Get<0>());
			ReferenceLength.Add(Tether.Get<2>());
		}
	}
}
}

void FClothEngineTools::GenerateTethers(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& WeightMapName, const bool bGenerateGeodesicTethers, const FVector2f& MaxDistanceValue)
{
	FCollectionClothFacade ClothFacade(ClothCollection);
	FClothGeometryTools::DeleteTethers(ClothCollection);
	if (ClothFacade.HasWeightMap(WeightMapName))
	{
		FClothTetherData TetherData;
		TArray<uint32> SimIndices;
		SimIndices.Reserve(ClothFacade.GetNumSimFaces() * 3);
		for (const FIntVector3& Face : ClothFacade.GetSimIndices3D())
		{
			// Exclude degenerate faces
			if (Face[0] != INDEX_NONE &&
				Face[1] != INDEX_NONE &&
				Face[2] != INDEX_NONE &&

				Face[0] != Face[1] &&
				Face[0] != Face[2] &&
				Face[1] != Face[2])
			{
				SimIndices.Add(Face[0]);
				SimIndices.Add(Face[1]);
				SimIndices.Add(Face[2]);
			}
		}

		if (MaxDistanceValue.Equals(FVector2f(0.f, 1.f)))
		{
			TetherData.GenerateTethers(ClothFacade.GetSimPosition3D(), TConstArrayView<uint32>(SimIndices), ClothFacade.GetWeightMap(WeightMapName), bGenerateGeodesicTethers);
		}
		else
		{
			const TSet<int32> KinematicVertices = FClothGeometryTools::GenerateKinematicVertices3D(ClothCollection, WeightMapName, MaxDistanceValue, NAME_None);
			TetherData.GenerateTethers(ClothFacade.GetSimPosition3D(), TConstArrayView<uint32>(SimIndices), KinematicVertices, bGenerateGeodesicTethers);
		}

		Private::AppendTetherData(ClothFacade, TetherData);
	}
}

void FClothEngineTools::GenerateTethersFromSelectionSet(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& FixedEndSet, const bool bGeodesicTethers)
{
	FClothGeometryTools::DeleteTethers(ClothCollection);
	FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);

	if (SelectionFacade.HasSelection(FixedEndSet) && SelectionFacade.GetSelectionGroup(FixedEndSet) == UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D)
	{
		FCollectionClothFacade ClothFacade(ClothCollection);
		FClothTetherData TetherData;
		TArray<uint32> SimIndices;
		SimIndices.Reserve(ClothFacade.GetNumSimFaces() * 3);
		for (const FIntVector3& Face : ClothFacade.GetSimIndices3D())
		{
			// Exclude degenerate faces
			if (Face[0] != INDEX_NONE &&
				Face[1] != INDEX_NONE &&
				Face[2] != INDEX_NONE &&

				Face[0] != Face[1] &&
				Face[0] != Face[2] &&
				Face[1] != Face[2])
			{
				SimIndices.Add(Face[0]);
				SimIndices.Add(Face[1]);
				SimIndices.Add(Face[2]);
			}
		}

		TetherData.GenerateTethers(ClothFacade.GetSimPosition3D(), TConstArrayView<uint32>(SimIndices), SelectionFacade.GetSelectionSet(FixedEndSet), bGeodesicTethers);
		Private::AppendTetherData(ClothFacade, TetherData);
	}
}

void FClothEngineTools::GenerateTethersFromCustomSelectionSets(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& InFixedEndSet, const TArray<TPair<FName, FName>>& CustomTetherEndSets, const bool bGeodesicTethers)
{
	FClothGeometryTools::DeleteTethers(ClothCollection);
	FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);
	if (SelectionFacade.HasSelection(InFixedEndSet) && SelectionFacade.GetSelectionGroup(InFixedEndSet) == UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D)
	{

		FCollectionClothFacade ClothFacade(ClothCollection);
		TArray<uint32> SimIndices;
		SimIndices.Reserve(ClothFacade.GetNumSimFaces() * 3);
		for (const FIntVector3& Face : ClothFacade.GetSimIndices3D())
		{
			// Exclude degenerate faces
			if (Face[0] != INDEX_NONE &&
				Face[1] != INDEX_NONE &&
				Face[2] != INDEX_NONE &&

				Face[0] != Face[1] &&
				Face[0] != Face[2] &&
				Face[1] != Face[2])
			{
				SimIndices.Add(Face[0]);
				SimIndices.Add(Face[1]);
				SimIndices.Add(Face[2]);
			}
		}

		const TSet<int32>& FixedEndSet = SelectionFacade.GetSelectionSet(InFixedEndSet);

		for (const TPair<FName, FName>& TetherEnds : CustomTetherEndSets)
		{
			const FName& CustomDynamicEndSet = TetherEnds.Get<0>();
			const FName& CustomFixedEndSet = TetherEnds.Get<1>();
			if (SelectionFacade.HasSelection(CustomFixedEndSet) && SelectionFacade.GetSelectionGroup(CustomFixedEndSet) == UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D &&
				SelectionFacade.HasSelection(CustomDynamicEndSet) && SelectionFacade.GetSelectionGroup(CustomDynamicEndSet) == UE::Chaos::ClothAsset::ClothCollectionGroup::SimVertices3D)
			{
				FClothTetherData TetherData;
				TetherData.GenerateTethers(ClothFacade.GetSimPosition3D(), TConstArrayView<uint32>(SimIndices), FixedEndSet, SelectionFacade.GetSelectionSet(CustomDynamicEndSet), SelectionFacade.GetSelectionSet(CustomFixedEndSet), bGeodesicTethers);
				Private::AppendTetherData(ClothFacade, TetherData);
			}
		}
	}
}

FPointWeightMap FClothEngineTools::GetMaxDistanceWeightMap(const TSharedRef<const FManagedArrayCollection>& ClothCollection, const int32 NumLodSimVertices)
{
	FCollectionClothConstFacade ClothFacade(ClothCollection);
	::Chaos::Softs::FCollectionPropertyConstFacade PropertyFacade(ClothCollection);
	return GetMaxDistanceWeightMap(ClothFacade, PropertyFacade, NumLodSimVertices);
}

FPointWeightMap FClothEngineTools::GetMaxDistanceWeightMap(const FCollectionClothConstFacade& ClothFacade, const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, const int32 NumLodSimVertices)
{
	int32 MaxDistancePropertyKeyIndex;
	static const FName MaxDistanceName(TEXT("MaxDistance"), EFindName::FNAME_Find);
	check(MaxDistanceName != NAME_None);
	const FString MaxDistanceString = PropertyFacade.GetStringValue(MaxDistanceName, MaxDistanceName.ToString(), &MaxDistancePropertyKeyIndex);
	const bool bHasMaxDistanceProperty = (MaxDistancePropertyKeyIndex != INDEX_NONE);
	const float MaxDistanceOffset = bHasMaxDistanceProperty ? PropertyFacade.GetLowValue<float>(MaxDistancePropertyKeyIndex) : TNumericLimits<float>::Max();  // Uses infinite distance when no MaxDistance properties are set
	const float MaxDistanceScale = bHasMaxDistanceProperty ? PropertyFacade.GetHighValue<float>(MaxDistancePropertyKeyIndex) - MaxDistanceOffset : 0.f;
	const TConstArrayView<float> MaxDistanceWeightMap = ClothFacade.GetWeightMap(FName(MaxDistanceString));

	return (MaxDistanceWeightMap.Num() == NumLodSimVertices) ?
		FPointWeightMap(MaxDistanceWeightMap, MaxDistanceOffset, MaxDistanceScale) :
		FPointWeightMap(NumLodSimVertices, MaxDistanceOffset);
}

int32 FClothEngineTools::CalculateReferenceBoneIndex(const TArray<int32>& UsedBones, const FReferenceSkeleton& ReferenceSkeleton)
{
	// Starts at root
	int32 ReferenceBoneIndex = 0;

	// List of valid paths to the root bone from each weighted bone
	TArray<TArray<int32>> PathsToRoot;

	const int32 NumUsedBones = UsedBones.Num();
	PathsToRoot.Reserve(NumUsedBones);

	// Compute paths to the root bone
	for (int32 UsedBoneIndex = 0; UsedBoneIndex < NumUsedBones; ++UsedBoneIndex)
	{
		PathsToRoot.AddDefaulted();
		TArray<int32>& Path = PathsToRoot.Last();

		int32 CurrentBone = UsedBones[UsedBoneIndex];
		Path.Add(CurrentBone);

		while (CurrentBone != 0 && CurrentBone != INDEX_NONE)
		{
			CurrentBone = ReferenceSkeleton.GetParentIndex(CurrentBone);
			Path.Add(CurrentBone);
		}
	}

	// Paths are from leaf->root, we want the other way
	for (TArray<int32>& Path : PathsToRoot)
	{
		Algo::Reverse(Path);
	}

	// Verify the last common bone in all paths as the root of the sim space
	const int32 NumPaths = PathsToRoot.Num();
	if (NumPaths > 0)
	{
		TArray<int32>& FirstPath = PathsToRoot[0];

		const int32 FirstPathSize = FirstPath.Num();
		for (int32 PathEntryIndex = 0; PathEntryIndex < FirstPathSize; ++PathEntryIndex)
		{
			const int32 CurrentQueryIndex = FirstPath[PathEntryIndex];
			bool bValidRoot = true;

			for (int32 PathIndex = 1; PathIndex < NumPaths; ++PathIndex)
			{
				if (!PathsToRoot[PathIndex].Contains(CurrentQueryIndex))
				{
					bValidRoot = false;
					break;
				}
			}

			if (bValidRoot)
			{
				ReferenceBoneIndex = CurrentQueryIndex;
			}
			else
			{
				// Once we fail to find a valid root we're done.
				break;
			}
		}
	}
	else
	{
		// Just use the root
		ReferenceBoneIndex = 0;
	}
	return ReferenceBoneIndex;
}


int32 FClothEngineTools::CalculateReferenceBoneIndex(const TSharedRef<const FManagedArrayCollection>& ClothCollection, const FReferenceSkeleton& ReferenceSkeleton)
{
	FCollectionClothConstFacade ClothFacade(ClothCollection);
	TConstArrayView<TArray<int32>> SimBoneIndices = ClothFacade.GetSimBoneIndices();
	TConstArrayView<TArray<float>> SimBoneWeights = ClothFacade.GetSimBoneWeights();

	TSet<int32> UsedBones;
	UsedBones.Reserve(ReferenceSkeleton.GetRawBoneNum());
	for (int32 VertexIndex = 0; VertexIndex < SimBoneIndices.Num(); ++VertexIndex)
	{
		check(SimBoneIndices[VertexIndex].Num() == SimBoneWeights[VertexIndex].Num());
		for (int32 BoneIndex = 0; BoneIndex < SimBoneIndices[VertexIndex].Num(); ++BoneIndex)
		{
			if (SimBoneWeights[VertexIndex][BoneIndex] > UE_SMALL_NUMBER)
			{
				UsedBones.Add(SimBoneIndices[VertexIndex][BoneIndex]);
			}
		}
	}

	return CalculateReferenceBoneIndex(UsedBones.Array(), ReferenceSkeleton);
}
}  // End namespace UE::Chaos::ClothAsset
