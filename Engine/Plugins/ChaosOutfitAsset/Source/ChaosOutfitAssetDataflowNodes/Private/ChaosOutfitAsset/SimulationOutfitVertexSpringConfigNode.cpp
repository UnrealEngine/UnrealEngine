// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosOutfitAsset/SimulationOutfitVertexSpringConfigNode.h"
#include "Algo/AnyOf.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/SpringConstructionTools.h"
#include "ChaosOutfitAsset/Outfit.h"
#include "ChaosOutfitAsset/OutfitCrossClothSprings.h"
#include "ChaosOutfitAsset/OutfitSpringNodeTools.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimulationOutfitVertexSpringConfigNode)

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetSimulationOutfitVertexSpringConfigNode"

namespace UE::Chaos::OutfitAsset::Private
{
	static TArray<FIntVector2> BuildVertexPairs(
		EChaosOutfitAssetVertexSpringConstructionMethod ConstructionMethod,
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetVertices,
		TConstArrayView<FVector3f> SourcePositions,
		TConstArrayView<FVector3f> TargetPositions)
	{
		using namespace ClothAsset;
		constexpr bool bIsSameMesh = false;
		TSet<FIntVector2> VertexPairSet;
		switch (ConstructionMethod)
		{
		case EChaosOutfitAssetVertexSpringConstructionMethod::SourceToClosestTarget:
			FSpringConstructionTools::AppendSourceToClosestTarget(SourceVertices, TargetVertices, SourcePositions, TargetPositions, bIsSameMesh, VertexPairSet);
			break;

		case EChaosOutfitAssetVertexSpringConstructionMethod::ClosestSourceToClosestTarget:
		{
			FSpringConstructionTools::AppendSourceToClosestTarget(SourceVertices, TargetVertices, SourcePositions, TargetPositions, bIsSameMesh, VertexPairSet);
			TSet<FIntVector2> ReversePairSet;
			FSpringConstructionTools::AppendSourceToClosestTarget(TargetVertices, SourceVertices, TargetPositions, SourcePositions, bIsSameMesh, ReversePairSet);
			for (const FIntVector2& ReversePair : ReversePairSet)
			{
				VertexPairSet.Add(FIntVector2(ReversePair[1], ReversePair[0]));
			}
			break;
		}

		case EChaosOutfitAssetVertexSpringConstructionMethod::AllSourceToAllTargets:
			FSpringConstructionTools::AppendSourceToAllTargets(SourceVertices, TargetVertices, SourcePositions.Num(), TargetPositions.Num(), bIsSameMesh, VertexPairSet);
			break;

		default:
			checkNoEntry();
		}
		return VertexPairSet.Array();
	}
}

FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Outfit);
	RegisterInputConnection(&VertexSpringExtensionStiffness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&VertexSpringCompressionStiffness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&VertexSpringDamping.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	for (int32 Index = 0; Index < NumInitialConstructionSets; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialConstructionSets * 2);  // Update NumRequiredInputs when adding inputs, PostSerialize relies on it
	RegisterOutputConnection(&Outfit, &Outfit);
	RegisterOutputConnection(&CrossClothCollections);
}

TArray<UE::Dataflow::FPin> FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::AddPins()
{
	const int32 Index = ConstructionSets.AddDefaulted();
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	// The member names disambiguate the first member from the element itself, which share the same address
	for (const FDataflowInput* const Input : {
		&RegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexSpringConstructionSet, SourceVertexSelection)),
		&RegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexSpringConstructionSet, TargetVertexSelection)) })
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	return Pins;
}

TArray<UE::Dataflow::FPin> FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::GetPinsToRemove() const
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	for (const UE::Dataflow::TConnectionReference<FString>& Reference : { GetSourceConnectionReference(Index), GetTargetConnectionReference(Index) })
	{
		if (const FDataflowInput* const Input = FindInput(Reference))
		{
			Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
		}
	}
	return Pins;
}

void FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	const FDataflowInput* const SourceInput = FindInput(GetSourceConnectionReference(Index));
	const FDataflowInput* const TargetInput = FindInput(GetTargetConnectionReference(Index));
	check(SourceInput || TargetInput);
	const bool bIsSourceInput = SourceInput && SourceInput->GetName() == Pin.Name;
	const bool bIsTargetInput = TargetInput && TargetInput->GetName() == Pin.Name;
	if ((bIsSourceInput && !TargetInput) || (bIsTargetInput && !SourceInput))
	{
		// Both pins of the set are gone, drop the set
		ConstructionSets.SetNum(Index);
	}
	return FDataflowNode::OnPinRemoved(Pin);
}

void FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::PostSerialize(const FArchive& Ar)
{
	// Restore the pins of the added construction sets so they can be reconnected on load
	if (Ar.IsLoading())
	{
		check(ConstructionSets.Num() >= NumInitialConstructionSets);
		for (int32 Index = 0; Index < NumInitialConstructionSets; ++Index)
		{
			check(FindInput(GetSourceConnectionReference(Index)));
			check(FindInput(GetTargetConnectionReference(Index)));
		}
		for (int32 Index = NumInitialConstructionSets; Index < ConstructionSets.Num(); ++Index)
		{
			FindOrRegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexSpringConstructionSet, SourceVertexSelection));
			FindOrRegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexSpringConstructionSet, TargetVertexSelection));
		}

		if (Ar.IsTransacting())
		{
			// Undo of an added set: the pins outlive the array, unregister them
			const int32 NumRegisteredInputs = GetNumInputs();
			check(NumRegisteredInputs >= NumRequiredInputs + NumInitialConstructionSets * 2);
			const int32 NumConstructionSets = ConstructionSets.Num();
			const int32 NumRegisteredConstructionSets = (NumRegisteredInputs - NumRequiredInputs) / 2;
			if (NumRegisteredConstructionSets > NumConstructionSets)
			{
				// Temporarily grow the array so the stale connection references can be built
				ConstructionSets.SetNum(NumRegisteredConstructionSets);
				for (int32 Index = NumConstructionSets; Index < ConstructionSets.Num(); ++Index)
				{
					UnregisterInputConnection(GetTargetConnectionReference(Index));
					UnregisterInputConnection(GetSourceConnectionReference(Index));
				}
				ConstructionSets.SetNum(NumConstructionSets);
			}
		}
		else
		{
			ensureAlways(ConstructionSets.Num() * 2 + NumRequiredInputs == GetNumInputs());
		}
	}
}

UE::Dataflow::TConnectionReference<FString> FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::GetSourceConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].SourceVertexSelection, Index, &ConstructionSets };
}

UE::Dataflow::TConnectionReference<FString> FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::GetTargetConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].TargetVertexSelection, Index, &ConstructionSets };
}

void FChaosOutfitAssetSimulationOutfitVertexSpringConfigNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	using namespace UE::Chaos::ClothAsset;
	using namespace UE::Chaos::OutfitAsset;

	if (!Out->IsA(&Outfit) && !Out->IsA(&CrossClothCollections))
	{
		return;
	}

	auto ForwardUnchanged = [this, &Context]()
		{
			SafeForwardInput(Context, &Outfit, &Outfit);
			SetValue(Context, TArray<FManagedArrayCollection>(), &CrossClothCollections);
		};

	const TObjectPtr<const UChaosOutfit>& InOutfit = GetValue(Context, &Outfit);
	if (!InOutfit)
	{
		ForwardUnchanged();
		return;
	}

	const int32 NumLods = InOutfit->GetNumLods();
	const int32 NumSets = ConstructionSets.Num();

	// Validate every set at every LOD before writing anything, so a bad set doesn't leave the outfit half tied
	TArray<TArray<FOutfitSpringNodeTools::FSpringPiecePair>> SetLodPiecePairs;  // [Set][LOD]
	SetLodPiecePairs.SetNum(NumSets);
	for (int32 SetIndex = 0; SetIndex < NumSets; ++SetIndex)
	{
		TArray<FOutfitSpringNodeTools::FSpringPiecePair>& LodPiecePairs = SetLodPiecePairs[SetIndex];
		LodPiecePairs.SetNum(NumLods);
		if (FOutfitSpringNodeTools::WarnOnIncompleteSelections(Context, *this, GetSourceConnectionReference(SetIndex), GetTargetConnectionReference(SetIndex), SetIndex))
		{
			continue;
		}
		const FName SourceSelectionName(GetValue(Context, GetSourceConnectionReference(SetIndex)));
		const FName TargetSelectionName(GetValue(Context, GetTargetConnectionReference(SetIndex)));
		bool bFoundSelections = false;
		for (int32 LodIndex = 0; LodIndex < NumLods; ++LodIndex)
		{
			const FText Error = FOutfitSpringNodeTools::FindSpringPiecePair(*InOutfit, LodIndex, SourceSelectionName, ClothCollectionGroup::SimVertices3D, TargetSelectionName, ClothCollectionGroup::SimVertices3D, LodPiecePairs[LodIndex]);
			if (!Error.IsEmpty())
			{
				Context.Error(Error, this);
				ForwardUnchanged();
				return;
			}
			bFoundSelections |= LodPiecePairs[LodIndex].IsSet();
		}
		if (!bFoundSelections)
		{
			Context.Error(FText::Format(LOCTEXT("SelectionsNotFound", "Vertex selections '{0}' and '{1}' aren't found on any piece of the Outfit at any LOD."), FText::FromName(SourceSelectionName), FText::FromName(TargetSelectionName)), this);
			ForwardUnchanged();
			return;
		}
	}

	const TObjectPtr<UChaosOutfit> OutOutfit = NewObject<UChaosOutfit>();
	OutOutfit->Append(*InOutfit);
	TArray<TSharedRef<const FManagedArrayCollection>>& OutCrossClothCollections = OutOutfit->GetCrossClothCollections();

	constexpr FOutfitCrossClothSprings::ESpringType SpringType = FOutfitCrossClothSprings::ESpringType::VertexSpring;
	const FString FullConstraintSetName = FOutfitCrossClothSprings::MakeConstraintSetName(SpringType, ConstraintSetName);
	const FString ExtensionStiffnessWeightMap = GetValue(Context, &VertexSpringExtensionStiffness.WeightMap);
	const FString CompressionStiffnessWeightMap = GetValue(Context, &VertexSpringCompressionStiffness.WeightMap);
	const FString DampingWeightMap = GetValue(Context, &VertexSpringDamping.WeightMap);

	for (int32 LodIndex = 0; LodIndex < NumLods; ++LodIndex)
	{
		if (!Algo::AnyOf(SetLodPiecePairs, [LodIndex](const TArray<FOutfitSpringNodeTools::FSpringPiecePair>& LodPiecePairs) { return LodPiecePairs[LodIndex].IsSet(); }))
		{
			continue;
		}

		while (OutCrossClothCollections.Num() <= LodIndex)
		{
			OutCrossClothCollections.Emplace(MakeShared<FManagedArrayCollection>());
		}
		const TSharedRef<FManagedArrayCollection> LodCrossClothCollection = MakeShared<FManagedArrayCollection>(*OutCrossClothCollections[LodIndex]);

		// All sets of this node share the constraint set name and its properties, another node using the name is an error
		const Chaos::Softs::FCollectionPropertyConstFacade ExistingProperties(LodCrossClothCollection);
		if (ExistingProperties.IsValid() && ExistingProperties.GetKeyNameIndex(FOutfitCrossClothSprings::MakeEnableKey(SpringType, FullConstraintSetName)) != INDEX_NONE)
		{
			Context.Error(
				FText::Format(
					LOCTEXT("ExistingSet", "Constraint set '{0}' already exists at LOD {1}, its stiffness and damping properties would be shared by both nodes. Set a unique Constraint Set Name on this node."),
					FText::FromString(FullConstraintSetName), LodIndex),
				this);
			ForwardUnchanged();
			return;
		}

		for (int32 SetIndex = 0; SetIndex < NumSets; ++SetIndex)
		{
			const FOutfitSpringNodeTools::FSpringPiecePair& PiecePair = SetLodPiecePairs[SetIndex][LodIndex];
			if (!PiecePair.IsSet())
			{
				continue;
			}
			const FChaosOutfitPiece& SourcePiece = InOutfit->GetPieces()[PiecePair.Source.PieceIndex];
			const FChaosOutfitPiece& TargetPiece = InOutfit->GetPieces()[PiecePair.Target.PieceIndex];
			const FCollectionClothConstFacade SourceClothFacade(SourcePiece.Collections[LodIndex]);
			const FCollectionClothConstFacade TargetClothFacade(TargetPiece.Collections[LodIndex]);
			const TConstArrayView<FVector3f> SourcePositions = SourceClothFacade.GetSimPosition3D();
			const TConstArrayView<FVector3f> TargetPositions = TargetClothFacade.GetSimPosition3D();

			const TArray<FIntVector2> VertexPairs = Private::BuildVertexPairs(ConstructionSets[SetIndex].ConstructionMethod, PiecePair.Source.Elements, PiecePair.Target.Elements, SourcePositions, TargetPositions);
			if (VertexPairs.IsEmpty())
			{
				Context.Warning(FText::Format(LOCTEXT("NoSprings", "No springs were generated between pieces '{0}' and '{1}' at LOD {2}."), FText::FromName(SourcePiece.Name), FText::FromName(TargetPiece.Name), LodIndex), this);
				continue;
			}

			// Spring end points, one vertex with a unit weight on each side
			const int32 NumSprings = VertexPairs.Num();
			TArray<TArray<int32>> SourceIndices;
			TArray<TArray<int32>> TargetIndices;
			TArray<TArray<float>> UnitWeights;
			TArray<float> RestLengths;
			SourceIndices.Reserve(NumSprings);
			TargetIndices.Reserve(NumSprings);
			UnitWeights.Init(TArray<float>({ 1.f }), NumSprings);
			RestLengths.Reserve(NumSprings);
			for (const FIntVector2& VertexPair : VertexPairs)
			{
				SourceIndices.Add({ VertexPair[0] });
				TargetIndices.Add({ VertexPair[1] });
				RestLengths.Add(FVector3f::Dist(SourcePositions[VertexPair[0]], TargetPositions[VertexPair[1]]) * RestLengthScale);
			}

			FOutfitCrossClothSprings::FSpringSetProperties SpringSetProperties;
			SpringSetProperties.ExtensionStiffness = FVector2f(VertexSpringExtensionStiffness.Low, VertexSpringExtensionStiffness.High);
			SpringSetProperties.CompressionStiffness = FVector2f(VertexSpringCompressionStiffness.Low, VertexSpringCompressionStiffness.High);
			SpringSetProperties.DampingRatio = FVector2f(VertexSpringDamping.Low, VertexSpringDamping.High);
			SpringSetProperties.ExtensionStiffnessScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, ExtensionStiffnessWeightMap, SourceIndices, UnitWeights, TargetIndices, UnitWeights);
			SpringSetProperties.CompressionStiffnessScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, CompressionStiffnessWeightMap, SourceIndices, UnitWeights, TargetIndices, UnitWeights);
			SpringSetProperties.DampingRatioScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, DampingWeightMap, SourceIndices, UnitWeights, TargetIndices, UnitWeights);

			FOutfitCrossClothSprings::AddSpringSet(
				LodCrossClothCollection,
				SpringType,
				ConstraintSetName,
				{ SourcePiece.AssetGuid, SourceIndices, UnitWeights },
				{ TargetPiece.AssetGuid, TargetIndices, UnitWeights },
				RestLengths,
				SpringSetProperties);
		}
		OutCrossClothCollections[LodIndex] = LodCrossClothCollection;
	}

	TArray<FManagedArrayCollection> OutCollectionCopies;
	OutCollectionCopies.Reserve(OutCrossClothCollections.Num());
	for (const TSharedRef<const FManagedArrayCollection>& CrossClothCollection : OutCrossClothCollections)
	{
		OutCollectionCopies.Emplace(*CrossClothCollection);
	}
	SetValue<TObjectPtr<const UChaosOutfit>>(Context, OutOutfit, &Outfit);
	SetValue(Context, MoveTemp(OutCollectionCopies), &CrossClothCollections);
}

#undef LOCTEXT_NAMESPACE
