// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Math/Vector2D.h"

struct FManagedArrayCollection;
class FName;
class FSkeletalMeshLODModel;
#if WITH_EDITOR
namespace UE::Geometry { class FDynamicMesh3; }
#endif

namespace UE::Chaos::ClothAsset
{
	/**
	 *  Tools operating on cloth collections with Engine dependency
	 */
	struct CHAOSCLOTHASSETENGINE_API FClothEngineTools
	{
		/** Generate tether data. */
		static void GenerateTethers(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& WeightMap, const bool bGeodesicTethers, const FVector2f& MaxDistanceValue = FVector2f(0.f, 1.f));
		static void GenerateTethersFromSelectionSet(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& FixedEndSet, const bool bGeodesicTethers);
		/** @param CustomTetherEndSets: First element of each pair is DynamicSet, second is FixedSet */
		static void GenerateTethersFromCustomSelectionSets(const TSharedRef<FManagedArrayCollection>& ClothCollection, const FName& FixedEndSet, const TArray<TPair<FName, FName>>& CustomTetherEndSets, const bool bGeodesicTethers);

#if WITH_EDITOR
		/** Build a DynamicMesh from a sim mesh. */
		static void BuildDynamicMeshFromSimMesh(UE::Geometry::FDynamicMesh3& DynamicMesh, const TSharedRef<const FManagedArrayCollection>& ClothCollection);

		/**
		 * Build a DynamicMesh from a render mesh.
		 * Use the material offset to add to the final material group id if the material list doesn't start at 0.
		 */
		static void BuildDynamicMeshFromRenderMesh(UE::Geometry::FDynamicMesh3& DynamicMesh, const TSharedRef<const FManagedArrayCollection>& ClothCollection, int32 MaterialOffset = 0);
#endif  // #if WITH_EDITOR
	};
}  // End namespace UE::Chaos::ClothAsset