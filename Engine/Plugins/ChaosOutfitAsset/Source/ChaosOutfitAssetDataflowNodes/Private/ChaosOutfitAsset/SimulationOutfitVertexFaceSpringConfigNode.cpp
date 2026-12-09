// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosOutfitAsset/SimulationOutfitVertexFaceSpringConfigNode.h"
#include "Algo/AnyOf.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/SpringConstructionTools.h"
#include "ChaosOutfitAsset/Outfit.h"
#include "ChaosOutfitAsset/OutfitCrossClothSprings.h"
#include "ChaosOutfitAsset/OutfitSpringNodeTools.h"
#include "Dataflow/DataflowInputOutput.h"

#if WITH_EDITOR
#include "ChaosClothAsset/ClothDataflowViewModes.h"
#include "Dataflow/DataflowDebugDrawInterface.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimulationOutfitVertexFaceSpringConfigNode)

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode"

namespace UE::Chaos::OutfitAsset::Private
{
	static ClothAsset::FSpringConstructionTools::FMesh MakeMesh(const ClothAsset::FCollectionClothConstFacade& ClothFacade)
	{
		return { ClothFacade.GetSimPosition3D(), ClothFacade.GetSimNormal(), ClothFacade.GetSimIndices3D() };
	}

	static TSet<ClothAsset::FSpringConstructionTools::FVertexFacePair> BuildVertexFacePairs(
		const FChaosOutfitAssetVertexFaceSpringConstructionSet& ConstructionSet,
		const TSet<int32>& SourceVertices,
		const TSet<int32>& TargetFaces,
		const ClothAsset::FSpringConstructionTools::FMesh& Source,
		const ClothAsset::FSpringConstructionTools::FMesh& Target)
	{
		using namespace ClothAsset;
		constexpr bool bIsSameMesh = false;
		constexpr int32 NoNeighborExclusion = 0;  // Same mesh only
		TSet<FSpringConstructionTools::FVertexFacePair> Pairs;
		switch (ConstructionSet.ConstructionMethod)
		{
		case EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToClosestTarget:
			FSpringConstructionTools::AppendVertexToClosestFace(SourceVertices, TargetFaces, Source, Target, bIsSameMesh, Pairs);
			break;
		case EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget:
			FSpringConstructionTools::AppendVertexToRayHitFace(SourceVertices, TargetFaces, Source, Target, ConstructionSet.bFlipRayNormal, ConstructionSet.MaxRayLength, bIsSameMesh, Pairs);
			break;
		case EChaosOutfitAssetVertexFaceSpringConstructionMethod::AllWithinRadius:
			FSpringConstructionTools::AppendVertexToFacesWithinRadius(SourceVertices, TargetFaces, Source, Target, ConstructionSet.Radius, NoNeighborExclusion, bIsSameMesh, Pairs);
			break;
		case EChaosOutfitAssetVertexFaceSpringConstructionMethod::Tetrahedralize:
			FSpringConstructionTools::AppendVertexToTetrahedralizedFaces(SourceVertices, TargetFaces, Source, Target, ConstructionSet.bSkipZeroVolumeTets, bIsSameMesh, Pairs);
			break;
		default:
			checkNoEntry();
		}
		return Pairs;
	}

	static ::Chaos::Softs::FPBDFlatWeightMapView MakeThicknessView(const ClothAsset::FCollectionClothConstFacade& ClothFacade, const FChaosOutfitAssetWeightedValue& Thickness, const FString& WeightMapName)
	{
		return ::Chaos::Softs::FPBDFlatWeightMapView(::Chaos::Softs::FSolverVec2(Thickness.Low, Thickness.High), ClothFacade.GetWeightMap(FName(WeightMapName)), ClothFacade.GetNumSimVertices3D());
	}
}

FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Outfit);
	RegisterInputConnection(&Thickness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&VertexFaceSpringExtensionStiffness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&VertexFaceSpringCompressionStiffness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	RegisterInputConnection(&VertexFaceSpringDamping.WeightMap)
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

TArray<UE::Dataflow::FPin> FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::AddPins()
{
	const int32 Index = ConstructionSets.AddDefaulted();
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	// The member names disambiguate the first member from the element itself, which share the same address
	for (const FDataflowInput* const Input : {
		&RegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexFaceSpringConstructionSet, SourceVertexSelection)),
		&RegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexFaceSpringConstructionSet, TargetFaceSelection)) })
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	return Pins;
}

TArray<UE::Dataflow::FPin> FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::GetPinsToRemove() const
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

void FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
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

void FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::PostSerialize(const FArchive& Ar)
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
			FindOrRegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexFaceSpringConstructionSet, SourceVertexSelection));
			FindOrRegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosOutfitAssetVertexFaceSpringConstructionSet, TargetFaceSelection));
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

UE::Dataflow::TConnectionReference<FString> FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::GetSourceConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].SourceVertexSelection, Index, &ConstructionSets };
}

UE::Dataflow::TConnectionReference<FString> FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::GetTargetConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].TargetFaceSelection, Index, &ConstructionSets };
}

void FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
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
			const FText Error = FOutfitSpringNodeTools::FindSpringPiecePair(*InOutfit, LodIndex, SourceSelectionName, ClothCollectionGroup::SimVertices3D, TargetSelectionName, ClothCollectionGroup::SimFaces, LodPiecePairs[LodIndex]);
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
			Context.Error(FText::Format(LOCTEXT("SelectionsNotFound", "Selections '{0}' and '{1}' aren't found on any piece of the Outfit at any LOD."), FText::FromName(SourceSelectionName), FText::FromName(TargetSelectionName)), this);
			ForwardUnchanged();
			return;
		}
	}

	const TObjectPtr<UChaosOutfit> OutOutfit = NewObject<UChaosOutfit>();
	OutOutfit->Append(*InOutfit);
	TArray<TSharedRef<const FManagedArrayCollection>>& OutCrossClothCollections = OutOutfit->GetCrossClothCollections();

	const FOutfitCrossClothSprings::ESpringType SpringType = bUseTetRepulsionConstraints ? FOutfitCrossClothSprings::ESpringType::VertexFaceRepulsion : FOutfitCrossClothSprings::ESpringType::VertexFaceSpring;
	const FString FullConstraintSetName = FOutfitCrossClothSprings::MakeConstraintSetName(SpringType, ConstraintSetName);
	const FString ThicknessWeightMap = GetValue(Context, &Thickness.WeightMap);
	const FString ExtensionStiffnessWeightMap = GetValue(Context, &VertexFaceSpringExtensionStiffness.WeightMap);
	const FString CompressionStiffnessWeightMap = GetValue(Context, &VertexFaceSpringCompressionStiffness.WeightMap);
	const FString DampingWeightMap = GetValue(Context, &VertexFaceSpringDamping.WeightMap);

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
					LOCTEXT("ExistingSet", "Constraint set '{0}' already exists at LOD {1}, its properties would be shared by both nodes. Set a unique Constraint Set Name on this node."),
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
			const FSpringConstructionTools::FMesh SourceMesh = Private::MakeMesh(SourceClothFacade);
			const FSpringConstructionTools::FMesh TargetMesh = Private::MakeMesh(TargetClothFacade);

			const TSet<FSpringConstructionTools::FVertexFacePair> Pairs = Private::BuildVertexFacePairs(ConstructionSets[SetIndex], PiecePair.Source.Elements, PiecePair.Target.Elements, SourceMesh, TargetMesh);
			if (Pairs.IsEmpty())
			{
				Context.Warning(FText::Format(LOCTEXT("NoConstraints", "No constraints were generated between pieces '{0}' and '{1}' at LOD {2}."), FText::FromName(SourcePiece.Name), FText::FromName(TargetPiece.Name), LodIndex), this);
				continue;
			}

			TArray<int32> SourceVertices;
			TArray<FIntVector3> TargetVertices;
			TArray<FVector3f> TargetWeights;
			FSpringConstructionTools::ResolveVertexFacePairs(Pairs, SourceMesh, TargetMesh, SourceVertices, TargetVertices, TargetWeights);

			TArray<float> RestLengths;
			if (bUseThicknessMap)
			{
				FSpringConstructionTools::CalculateRestLengthsFromThickness(
					Private::MakeThicknessView(SourceClothFacade, Thickness, ThicknessWeightMap), Private::MakeThicknessView(TargetClothFacade, Thickness, ThicknessWeightMap),
					SourceVertices, TargetVertices, TargetWeights, RestLengths);
			}
			else
			{
				FSpringConstructionTools::CalculateRestLengthsFromPositions(SourceMesh.Positions, TargetMesh.Positions, SourceVertices, TargetVertices, TargetWeights, RestLengthScale, RestLengths);
			}

			// Spring end points, one source vertex and three target vertices with their barycentric weights
			const int32 NumConstraints = SourceVertices.Num();
			TArray<TArray<int32>> SourceIndicesArray;
			TArray<TArray<float>> SourceWeightsArray;
			TArray<TArray<int32>> TargetIndicesArray;
			TArray<TArray<float>> TargetWeightsArray;
			SourceIndicesArray.SetNum(NumConstraints);
			SourceWeightsArray.Init(TArray<float>({ 1.f }), NumConstraints);
			TargetIndicesArray.SetNum(NumConstraints);
			TargetWeightsArray.SetNum(NumConstraints);
			for (int32 Index = 0; Index < NumConstraints; ++Index)
			{
				SourceIndicesArray[Index] = { SourceVertices[Index] };
				TargetIndicesArray[Index] = { TargetVertices[Index][0], TargetVertices[Index][1], TargetVertices[Index][2] };
				TargetWeightsArray[Index] = { TargetWeights[Index][0], TargetWeights[Index][1], TargetWeights[Index][2] };
			}

			FOutfitCrossClothSprings::FSpringSetProperties SpringSetProperties;
			if (bUseTetRepulsionConstraints)
			{
				SpringSetProperties.RepulsionStiffness = VertexFaceRepulsionStiffness;
				SpringSetProperties.MaxRepulsionIters = VertexFaceMaxRepulsionIters;
			}
			else
			{
				SpringSetProperties.ExtensionStiffness = FVector2f(VertexFaceSpringExtensionStiffness.Low, VertexFaceSpringExtensionStiffness.High);
				SpringSetProperties.CompressionStiffness = FVector2f(VertexFaceSpringCompressionStiffness.Low, VertexFaceSpringCompressionStiffness.High);
				SpringSetProperties.DampingRatio = FVector2f(VertexFaceSpringDamping.Low, VertexFaceSpringDamping.High);
				SpringSetProperties.ExtensionStiffnessScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, ExtensionStiffnessWeightMap, SourceIndicesArray, SourceWeightsArray, TargetIndicesArray, TargetWeightsArray);
				SpringSetProperties.CompressionStiffnessScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, CompressionStiffnessWeightMap, SourceIndicesArray, SourceWeightsArray, TargetIndicesArray, TargetWeightsArray);
				SpringSetProperties.DampingRatioScales = FOutfitSpringNodeTools::ComputeWeightScales(SourceClothFacade, TargetClothFacade, DampingWeightMap, SourceIndicesArray, SourceWeightsArray, TargetIndicesArray, TargetWeightsArray);
			}

			FOutfitCrossClothSprings::AddSpringSet(
				LodCrossClothCollection,
				SpringType,
				ConstraintSetName,
				{ SourcePiece.AssetGuid, SourceIndicesArray, SourceWeightsArray },
				{ TargetPiece.AssetGuid, TargetIndicesArray, TargetWeightsArray },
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

#if WITH_EDITOR
bool FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::CanDebugDraw() const
{
	return true;
}

bool FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::CanDebugDrawViewMode(const FName& ViewModeName) const
{
	return ViewModeName == UE::Dataflow::FDataflowConstruction3DViewMode::Name || ViewModeName == UE::Chaos::ClothAsset::FCloth3DSimViewMode::Name;
}

void FChaosOutfitAssetSimulationOutfitVertexFaceSpringConfigNode::DebugDraw(UE::Dataflow::FContext& Context, IDataflowDebugDrawInterface& DataflowRenderingInterface, const FDebugDrawParameters& DebugDrawParameters) const
{
	using namespace UE::Chaos::ClothAsset;
	using namespace UE::Chaos::OutfitAsset;

	const TObjectPtr<const UChaosOutfit>& InOutfit = GetValue(Context, &Outfit);
	constexpr int32 LodIndex = 0;  // The LOD rendered by the outfit views
	if (!InOutfit || InOutfit->GetNumLods() <= LodIndex)
	{
		return;
	}

	for (int32 SetIndex = 0; SetIndex < ConstructionSets.Num(); ++SetIndex)
	{
		const FChaosOutfitAssetVertexFaceSpringConstructionSet& ConstructionSet = ConstructionSets[SetIndex];
		const bool bIsWithinRadius = ConstructionSet.ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::AllWithinRadius;
		const bool bIsRayIntersection = ConstructionSet.ConstructionMethod == EChaosOutfitAssetVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget;
		if (!bIsWithinRadius && !bIsRayIntersection)
		{
			continue;
		}
		FOutfitSpringNodeTools::FSpringPiecePair PiecePair;
		const FText Error = FOutfitSpringNodeTools::FindSpringPiecePair(
			*InOutfit, LodIndex,
			FName(GetValue(Context, GetSourceConnectionReference(SetIndex))), ClothCollectionGroup::SimVertices3D,
			FName(GetValue(Context, GetTargetConnectionReference(SetIndex))), ClothCollectionGroup::SimFaces,
			PiecePair);
		if (!Error.IsEmpty() || !PiecePair.IsSet())
		{
			continue;
		}

		const FCollectionClothConstFacade SourceClothFacade(InOutfit->GetPieces()[PiecePair.Source.PieceIndex].Collections[LodIndex]);
		const FSpringConstructionTools::FMesh SourceMesh = Private::MakeMesh(SourceClothFacade);
		DataflowRenderingInterface.SetColor(FLinearColor::IntToDistinctColor(SetIndex));
		if (bIsWithinRadius)
		{
			FSpringConstructionTools::DebugDrawVertexToFacesWithinRadius(DataflowRenderingInterface, PiecePair.Source.Elements, SourceMesh, ConstructionSet.Radius);
		}
		else
		{
			FSpringConstructionTools::DebugDrawVertexToRayHitFace(DataflowRenderingInterface, PiecePair.Source.Elements, SourceMesh, ConstructionSet.bFlipRayNormal, ConstructionSet.MaxRayLength);
		}
	}
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
