// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"
#include "PointWeightMap.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

struct FManagedArrayCollection;
class FName;
class FSkeletalMeshLODModel;
struct FReferenceSkeleton;
namespace Chaos
{
	namespace Softs
	{
		class FCollectionPropertyConstFacade;
	}
}

namespace UE::Chaos::ClothAsset
{
	class FCollectionClothConstFacade;

	/**
	 *  Tools operating on cloth collections with Engine dependency
	 */
	struct FClothEngineTools
	{
		/** Generate tether data. */
		static UE_API void GenerateTethers(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& WeightMap, const bool bGeodesicTethers, const FVector2f& MaxDistanceValue = FVector2f(0.f, 1.f));
		static UE_API void GenerateTethersFromSelectionSet(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& FixedEndSet, const bool bGeodesicTethers);
		/** @param CustomTetherEndSets: First element of each pair is DynamicSet, second is FixedSet */
		static UE_API void GenerateTethersFromCustomSelectionSets(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& FixedEndSet, const TArray<TPair<FName, FName>>& CustomTetherEndSets, const bool bGeodesicTethers);
	
		/** Retrieve the MaxDistance weight map from the cloth facades. Return an empty map if the collection doesn't match the requested NumLodSimVertices.*/
		static FPointWeightMap GetMaxDistanceWeightMap(const FCollectionClothConstFacade& ClothFacade, const ::Chaos::Softs::FCollectionPropertyConstFacade& PropertyFacade, const int32 NumLodSimVertices);
		/** Retrieve the MaxDistance weight map from the cloth collection. Return an empty map if the collection doesn't match the requested NumLodSimVertices. */
		static FPointWeightMap GetMaxDistanceWeightMap(const TSharedRef<const FManagedArrayCollection>& ClothCollection, const int32 NumLodSimVertices);

		/** Calculate ReferenceBone from bone closest to the root of all used bones */
		static UE_API int32 CalculateReferenceBoneIndex(const TArray<int32>& UsedBones, const FReferenceSkeleton& ReferenceSkeleton);
		/** Calculate ReferenceBone from bone closest to the root of all used weighted sim bones in a collection */
		static UE_API int32 CalculateReferenceBoneIndex(const TSharedRef<const FManagedArrayCollection>& ClothCollection, const FReferenceSkeleton& ReferenceSkeleton);
	};
}  // End namespace UE::Chaos::ClothAsset

#undef UE_API
