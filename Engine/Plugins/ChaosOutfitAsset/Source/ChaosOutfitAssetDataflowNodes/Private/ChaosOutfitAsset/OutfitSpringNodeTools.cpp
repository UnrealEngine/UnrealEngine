// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosOutfitAsset/OutfitSpringNodeTools.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosOutfitAsset/Outfit.h"
#include "Dataflow/DataflowInputOutput.h"
#include "Dataflow/DataflowNode.h"

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetSpringNodeTools"

namespace UE::Chaos::OutfitAsset
{
	// Find the single piece carrying the selection at this LOD, return an empty text on success
	static FText FindSpringPiece(const UChaosOutfit& Outfit, int32 LodIndex, FName SelectionName, FName ElementGroup, FOutfitSpringNodeTools::FSpringPiece& OutPiece)
	{
		using namespace ClothAsset;
		const TArray<FChaosOutfitPiece>& Pieces = Outfit.GetPieces();
		TArray<FString> PieceNames;
		for (int32 PieceIndex = 0; PieceIndex < Pieces.Num(); ++PieceIndex)
		{
			const FChaosOutfitPiece& Piece = Pieces[PieceIndex];
			if (!Piece.Collections.IsValidIndex(LodIndex))
			{
				continue;
			}
			const TSharedRef<const FManagedArrayCollection>& Collection = Piece.Collections[LodIndex];
			const FCollectionClothSelectionConstFacade SelectionFacade(Collection);
			if (!SelectionFacade.IsValid() || !SelectionFacade.HasSelection(SelectionName))
			{
				continue;
			}
			if (PieceNames.IsEmpty())
			{
				OutPiece.PieceIndex = PieceIndex;
				FClothGeometryTools::ConvertSelectionToNewGroupType(Collection, SelectionName, ElementGroup, OutPiece.Elements);
			}
			PieceNames.Add(Piece.Name.ToString());
		}

		if (PieceNames.Num() > 1)
		{
			OutPiece = FOutfitSpringNodeTools::FSpringPiece();
			return FText::Format(LOCTEXT("TooManyPieces", "Selection '{0}' is found on {1} pieces at LOD {2} ({3}). Exactly one piece must have it."),
				FText::FromName(SelectionName), PieceNames.Num(), LodIndex, FText::FromString(FString::Join(PieceNames, TEXT(", "))));
		}
		if (PieceNames.Num() == 1 && OutPiece.Elements.IsEmpty())
		{
			OutPiece = FOutfitSpringNodeTools::FSpringPiece();
			return FText::Format(LOCTEXT("EmptySelection", "Selection '{0}' on piece '{1}' at LOD {2} is empty or doesn't convert to the {3} group."),
				FText::FromName(SelectionName), FText::FromString(PieceNames[0]), LodIndex, FText::FromName(ElementGroup));
		}
		return FText();
	}

	FText FOutfitSpringNodeTools::FindSpringPiecePair(const UChaosOutfit& Outfit, int32 LodIndex, FName SourceSelectionName, FName SourceElementGroup, FName TargetSelectionName, FName TargetElementGroup, FSpringPiecePair& OutPair)
	{
		if (SourceSelectionName == TargetSelectionName)
		{
			OutPair = FSpringPiecePair();
			return FText::Format(LOCTEXT("SameSelection", "Source and target selections are both named '{0}'. Use two different selections, one on each piece."), FText::FromName(SourceSelectionName));
		}
		FText Error = FindSpringPiece(Outfit, LodIndex, SourceSelectionName, SourceElementGroup, OutPair.Source);
		if (Error.IsEmpty())
		{
			Error = FindSpringPiece(Outfit, LodIndex, TargetSelectionName, TargetElementGroup, OutPair.Target);
		}
		if (Error.IsEmpty())
		{
			const bool bHasSource = OutPair.Source.PieceIndex != INDEX_NONE;
			const bool bHasTarget = OutPair.Target.PieceIndex != INDEX_NONE;
			if (bHasSource != bHasTarget)
			{
				Error = FText::Format(LOCTEXT("MissingSelection", "Selection '{0}' is found at LOD {1} but '{2}' isn't found on any piece."),
					FText::FromName(bHasSource ? SourceSelectionName : TargetSelectionName), LodIndex, FText::FromName(bHasSource ? TargetSelectionName : SourceSelectionName));
			}
			else if (bHasSource && OutPair.Source.PieceIndex == OutPair.Target.PieceIndex)
			{
				Error = FText::Format(LOCTEXT("SamePiece", "Selections '{0}' and '{1}' are both on piece '{2}' at LOD {3}. Springs connect two different pieces."),
					FText::FromName(SourceSelectionName), FText::FromName(TargetSelectionName), FText::FromName(Outfit.GetPieces()[OutPair.Source.PieceIndex].Name), LodIndex);
			}
		}
		if (!Error.IsEmpty())
		{
			OutPair = FSpringPiecePair();
		}
		return Error;
	}

	bool FOutfitSpringNodeTools::WarnOnIncompleteSelections(UE::Dataflow::FContext& Context, const FDataflowNode& Node, const UE::Dataflow::TConnectionReference<FString>& SourceReference, const UE::Dataflow::TConnectionReference<FString>& TargetReference, int32 SetIndex)
	{
		const FName SourceSelectionName(Node.GetValue(Context, SourceReference));
		const FName TargetSelectionName(Node.GetValue(Context, TargetReference));
		if (SourceSelectionName.IsNone() || TargetSelectionName.IsNone())
		{
			Context.Warning(
				FText::Format(LOCTEXT("EmptySelectionName", "Construction set {0}: the {1} selection name is empty, the set is skipped. Type a selection name or connect the pin."),
					SetIndex, SourceSelectionName.IsNone() ? LOCTEXT("Source", "source") : LOCTEXT("Target", "target")),
				&Node);
			return true;
		}

		const FDataflowInput* const SourceInput = Node.FindInput(SourceReference);
		const FDataflowInput* const TargetInput = Node.FindInput(TargetReference);
		const bool bIsSourceConnected = SourceInput && SourceInput->IsConnected();
		const bool bIsTargetConnected = TargetInput && TargetInput->IsConnected();
		if (bIsSourceConnected != bIsTargetConnected)
		{
			Context.Warning(
				FText::Format(LOCTEXT("SingleConnectedSelection", "Construction set {0}: only the {1} selection pin is connected, the {2} selection uses the name typed on the node."),
					SetIndex, bIsSourceConnected ? LOCTEXT("Source", "source") : LOCTEXT("Target", "target"), bIsSourceConnected ? LOCTEXT("Target", "target") : LOCTEXT("Source", "source")),
				&Node);
		}
		return false;
	}

	TArray<float> FOutfitSpringNodeTools::ComputeWeightScales(
		const ClothAsset::FCollectionClothConstFacade& SourceClothFacade,
		const ClothAsset::FCollectionClothConstFacade& TargetClothFacade,
		const FString& WeightMapName,
		TConstArrayView<TArray<int32>> SourceIndices,
		TConstArrayView<TArray<float>> SourceWeights,
		TConstArrayView<TArray<int32>> TargetIndices,
		TConstArrayView<TArray<float>> TargetWeights)
	{
		const FName WeightMapFName(WeightMapName);
		const TConstArrayView<float> SourceMap = SourceClothFacade.GetWeightMap(WeightMapFName);
		const TConstArrayView<float> TargetMap = TargetClothFacade.GetWeightMap(WeightMapFName);
		const bool bHasSourceMap = !SourceMap.IsEmpty();
		const bool bHasTargetMap = !TargetMap.IsEmpty();
		const float Divisor = bHasSourceMap && bHasTargetMap ? 0.5f : 1.f;

		// Each end point weight is the map interpolated with the end point's (absolute) weights, which sum to 1
		auto InterpolateMap = [](TConstArrayView<float> Map, const TArray<int32>& Indices, const TArray<float>& Weights)
			{
				float Value = 0.f;
				for (int32 Index = 0; Index < Indices.Num(); ++Index)
				{
					Value += FMath::Abs(Weights[Index]) * (Map.IsValidIndex(Indices[Index]) ? Map[Indices[Index]] : 0.f);
				}
				return Value;
			};

		TArray<float> Scales;
		Scales.Reserve(SourceIndices.Num());
		for (int32 SpringIndex = 0; SpringIndex < SourceIndices.Num(); ++SpringIndex)
		{
			const float SourceWeight = bHasSourceMap ? InterpolateMap(SourceMap, SourceIndices[SpringIndex], SourceWeights[SpringIndex]) : 0.f;
			const float TargetWeight = bHasTargetMap ? InterpolateMap(TargetMap, TargetIndices[SpringIndex], TargetWeights[SpringIndex]) : 0.f;
			Scales.Add(FMath::Clamp(Divisor * (SourceWeight + TargetWeight), 0.f, 1.f));
		}
		return Scales;
	}
}

#undef LOCTEXT_NAMESPACE
