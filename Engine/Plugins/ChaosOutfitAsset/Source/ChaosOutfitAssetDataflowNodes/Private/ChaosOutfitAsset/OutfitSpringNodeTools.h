// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Dataflow/DataflowConnection.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

class UChaosOutfit;
struct FDataflowNode;
namespace UE::Chaos::ClothAsset { class FCollectionClothConstFacade; }
namespace UE::Dataflow { class FContext; }

namespace UE::Chaos::OutfitAsset
{
	/** Helpers shared by the outfit spring config nodes. */
	struct FOutfitSpringNodeTools
	{
		/** A piece of the outfit carrying a selection at one LOD, with the selection converted to the requested element group. */
		struct FSpringPiece
		{
			int32 PieceIndex = INDEX_NONE;  // INDEX_NONE when no piece has the selection at this LOD
			TSet<int32> Elements;
		};

		struct FSpringPiecePair
		{
			FSpringPiece Source;
			FSpringPiece Target;
			bool IsSet() const { return Source.PieceIndex != INDEX_NONE; }
		};

		/** Find the source and target pieces of a construction set at this LOD, each selection must be on exactly one piece and the two pieces must differ. Return an empty text on success. */
		static FText FindSpringPiecePair(const UChaosOutfit& Outfit, int32 LodIndex, FName SourceSelectionName, FName SourceElementGroup, FName TargetSelectionName, FName TargetElementGroup, FSpringPiecePair& OutPair);

		/**
		 * Warn about a construction set with an empty selection name (return true, the set is to be skipped),
		 * or with only one of its two selection pins connected while the other side silently uses the name typed on the node.
		 */
		static bool WarnOnIncompleteSelections(UE::Dataflow::FContext& Context, const FDataflowNode& Node, const UE::Dataflow::TConnectionReference<FString>& SourceReference, const UE::Dataflow::TConnectionReference<FString>& TargetReference, int32 SetIndex);

		/**
		 * Per-spring weight map scales, each end point weight being the map interpolated over the end point vertices:
		 * the mean of the two end point weights when both pieces have the map, the one side's weight when only one piece has it, 0 when none does.
		 */
		static TArray<float> ComputeWeightScales(
			const ClothAsset::FCollectionClothConstFacade& SourceClothFacade,
			const ClothAsset::FCollectionClothConstFacade& TargetClothFacade,
			const FString& WeightMapName,
			TConstArrayView<TArray<int32>> SourceIndices,
			TConstArrayView<TArray<float>> SourceWeights,
			TConstArrayView<TArray<int32>> TargetIndices,
			TConstArrayView<TArray<float>> TargetWeights);
	};
}
