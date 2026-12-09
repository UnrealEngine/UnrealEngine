// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/SimulationClothVertexFaceSpringConfigNode.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
#include "ChaosClothAsset/SpringConstructionTools.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Chaos/PBDFlatWeightMap.h"
#include "Dataflow/DataflowInputOutput.h"

#include "ChaosClothAsset/ClothDataflowTools.h"

#if WITH_EDITOR
#include "ChaosClothAsset/ClothDataflowViewModes.h"
#include "Dataflow/DataflowDebugDrawInterface.h"
#include "Dataflow/DataflowRenderingViewMode.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(SimulationClothVertexFaceSpringConfigNode)

#define LOCTEXT_NAMESPACE "SimulationClothVertexFaceSpringConfigNode"

FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosClothAssetSimulationBaseConfigNode(InParam, InGuid)
	, GenerateConstraints(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				CreateConstraints(Context);
			}))
{
	RegisterCollectionConnections();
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
	// Start with one set of option pins.
	for (int32 Index = 0; Index < NumInitialConstructionSets; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialConstructionSets * 2); // Update NumRequiredInputs if you add more Inputs. This is used by Serialize.
}

TArray<UE::Dataflow::FPin> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::AddPins()
{
	const int32 Index = ConstructionSets.AddDefaulted();
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	{
		const FDataflowInput& Input = RegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() });
	}
	{
		const FDataflowInput& Input = RegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() });
	}
	return Pins;
}

TArray<UE::Dataflow::FPin> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::GetPinsToRemove() const
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	if (const FDataflowInput* const Input = FindInput(GetSourceConnectionReference(Index)))
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	if (const FDataflowInput* const Input = FindInput(GetTargetConnectionReference(Index)))
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	return Pins;
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	const FDataflowInput* const FirstInput = FindInput(GetSourceConnectionReference(Index));
	const FDataflowInput* const SecondInput = FindInput(GetTargetConnectionReference(Index));
	check(FirstInput || SecondInput);
	const bool bIsFirstInput = FirstInput && FirstInput->GetName() == Pin.Name;
	const bool bIsSecondInput = SecondInput && SecondInput->GetName() == Pin.Name;
	if ((bIsFirstInput && !SecondInput) || (bIsSecondInput && !FirstInput))
	{
		// Both inputs removed. Remove array index.
		ConstructionSets.SetNum(Index);
	}
	return Super::OnPinRemoved(Pin);
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::PostSerialize(const FArchive& Ar)
{
	// Restore the pins when re-loading so they can get properly reconnected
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
			FindOrRegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
			FindOrRegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		}

		if (Ar.IsTransacting())
		{
			const int32 OrigNumRegisteredInputs = GetNumInputs();
			check(OrigNumRegisteredInputs >= NumRequiredInputs + NumInitialConstructionSets * 2);
			const int32 OrigNumConstructionSets = ConstructionSets.Num();
			const int32 OrigNumRegisteredConstructionSets = (OrigNumRegisteredInputs - NumRequiredInputs) / 2;

			if (OrigNumRegisteredConstructionSets > OrigNumConstructionSets)
			{
				ensure(Ar.IsTransacting());
				// Temporarily expand ConstructionSets so we can get connection references.
				ConstructionSets.SetNum(OrigNumRegisteredConstructionSets);
				for (int32 Index = OrigNumConstructionSets; Index < ConstructionSets.Num(); ++Index)
				{
					UnregisterInputConnection(GetTargetConnectionReference(Index));
					UnregisterInputConnection(GetSourceConnectionReference(Index));
				}
				ConstructionSets.SetNum(OrigNumConstructionSets);
			}
		}
		else
		{
			ensureAlways(ConstructionSets.Num() * 2 + NumRequiredInputs == GetNumInputs());
		}
	}
}

UE::Dataflow::TConnectionReference<FString> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::GetSourceConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].SourceVertexSelection.StringValue, Index, &ConstructionSets };
}

UE::Dataflow::TConnectionReference<FString> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::GetTargetConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].TargetFaceSelection.StringValue, Index, &ConstructionSets };
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::AddProperties(FPropertyHelper& PropertyHelper) const
{
	const FString TrimmedSetName = ConstraintSetName.TrimStartAndEnd();
	const FString KeySuffix = TrimmedSetName.IsEmpty() ? FString() : TEXT("_") + TrimmedSetName;
	if (bUseTetRepulsionConstraints)
	{
		PropertyHelper.SetProperty(FName(TEXT("VertexFaceRepulsionStiffness") + KeySuffix), VertexFaceRepulsionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
		PropertyHelper.SetProperty(FName(TEXT("VertexFaceMaxRepulsionIters") + KeySuffix), VertexFaceMaxRepulsionIters, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
	}
	else
	{
		PropertyHelper.SetPropertyWeighted(FName(TEXT("VertexFaceSpringExtensionStiffness") + KeySuffix), VertexFaceSpringExtensionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
		PropertyHelper.SetPropertyWeighted(FName(TEXT("VertexFaceSpringCompressionStiffness") + KeySuffix), VertexFaceSpringCompressionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
		PropertyHelper.SetPropertyWeighted(FName(TEXT("VertexFaceSpringDamping") + KeySuffix), VertexFaceSpringDamping, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
	}
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::EvaluateClothCollection(UE::Dataflow::FContext& Context, const TSharedRef<FManagedArrayCollection>& ClothCollection) const
{
	using namespace UE::Chaos::ClothAsset;
	Chaos::Softs::FEmbeddedSpringFacade SpringFacade(ClothCollection.Get(), ClothCollectionGroup::SimVertices3D);

	auto CheckVertexIndicesValidity = [](const TArray<TArray<int32>>& IndicesArray, const int32 VertexCount) -> bool
		{
			for (const TArray<int32>& Indices : IndicesArray)
			{
				for (const int32& Index : Indices)
				{
					if (Index < 0 || Index >= VertexCount)
					{
						return false;
					}
				}
			}
			return true;
		};

	FCollectionClothFacade ClothFacade(ClothCollection);
	if (ClothFacade.IsValid() && SpringFacade.IsValid())
	{
		const int32 NumConstraints = FMath::Min(SourceVertices.Num(), FMath::Min(TargetVertices.Num(), FMath::Min(TargetWeights.Num(), RestLengths.Num())));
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

		const bool bSourceIndicesAreValid = CheckVertexIndicesValidity(SourceIndicesArray, ClothFacade.GetNumSimVertices3D());
		if (!bSourceIndicesAreValid)
		{
			Context.Error(LOCTEXT("VertexFaceSpring_InvalidSourceIndices_v2", "invalid source indices detected, ignoring constraints, please regenerate constraints as the topology of the sim mesh may have changed"), this);
			return;
		}

		const bool bTargetIndicesAreValid = CheckVertexIndicesValidity(TargetIndicesArray, ClothFacade.GetNumSimVertices3D());
		if (!bTargetIndicesAreValid)
		{
			Context.Error(LOCTEXT("VertexFaceSpring_InvalidTargetIndices_v2", "invalid target indices detected, ignoring constraints, please regenerate constraints as the topology of the sim mesh may have changed"), this);
			return;
		}

		const FString ConstraintName = Chaos::Softs::FEmbeddedSpringBaseFacade::MakeConstraintSetName(
			bUseTetRepulsionConstraints ? TEXT("VertexFaceRepulsionConstraint") : TEXT("VertexFaceSpringConstraint"), ConstraintSetName.TrimStartAndEnd());

		// Append to the same-named set when one already exists, otherwise create it.
		bool bFound = false;
		for (int32 ConstraintIndex = 0; ConstraintIndex < SpringFacade.GetNumSpringConstraints(); ++ConstraintIndex)
		{
			Chaos::Softs::FEmbeddedSpringConstraintFacade SpringConstraintFacade = SpringFacade.GetSpringConstraint(ConstraintIndex);
			if (SpringConstraintFacade.GetConstraintEndPointNumIndices() == FUintVector2(1, 3) && SpringConstraintFacade.GetConstraintName() == ConstraintName)
			{
				Context.Warning(
					FText::Format(
						LOCTEXT("VertexFaceSpring_AppendingToExistingSet", "Appending springs to the existing constraint set '{0}', whose stiffness properties are shared by every node using that set. Set a unique Constraint Set Name on this node for independent properties."),
						FText::FromString(ConstraintName)),
					this);
				SpringConstraintFacade.Append(
					TConstArrayView<TArray<int32>>(SourceIndicesArray),
					TConstArrayView<TArray<float>>(SourceWeightsArray),
					TConstArrayView<TArray<int32>>(TargetIndicesArray),
					TConstArrayView<TArray<float>>(TargetWeightsArray),
					TConstArrayView<float>(RestLengths.GetData(), NumConstraints));
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			Chaos::Softs::FEmbeddedSpringConstraintFacade SpringConstraintFacade = SpringFacade.AddGetSpringConstraint();
			SpringConstraintFacade.Initialize(FUintVector2(1, 3),
				TConstArrayView<TArray<int32>>(SourceIndicesArray),
				TConstArrayView<TArray<float>>(SourceWeightsArray),
				TConstArrayView<TArray<int32>>(TargetIndicesArray),
				TConstArrayView<TArray<float>>(TargetWeightsArray),
				TConstArrayView<float>(RestLengths.GetData(), NumConstraints),
				ConstraintName
			);
		}
	}
}

TArray<FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::FConstructionSetData> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::GetConstructionSetData(UE::Dataflow::FContext& Context) const
{
	TArray<FConstructionSetData> ConstructionSetData;
	ConstructionSetData.SetNumUninitialized(ConstructionSets.Num());
	for (int32 Index = 0; Index < ConstructionSets.Num(); ++Index)
	{
		ConstructionSetData[Index].SourceSetName = *GetValue(Context, GetSourceConnectionReference(Index));
		ConstructionSetData[Index].TargetSetName = *GetValue(Context, GetTargetConnectionReference(Index));
		ConstructionSetData[Index].ConstructionMethod = ConstructionSets[Index].ConstructionMethod;
		ConstructionSetData[Index].bFlipRayNormal = ConstructionSets[Index].bFlipRayNormal;
		ConstructionSetData[Index].MaxRayLength = ConstructionSets[Index].MaxRayLength;
		ConstructionSetData[Index].Radius = ConstructionSets[Index].Radius;
		ConstructionSetData[Index].DisableNeighborDistance = ConstructionSets[Index].DisableNeighborDistance;
		ConstructionSetData[Index].bSkipZeroVolumeTets = ConstructionSets[Index].bSkipZeroVolumeTets;
	}
	return ConstructionSetData;
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::CreateConstraints(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;
	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

	FCollectionClothConstFacade ClothFacade(ClothCollection);
	FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);
	if (ClothFacade.IsValid() && SelectionFacade.IsValid())
	{
		TSet<FSpringConstructionTools::FVertexFacePair> Constraints;
		const TArray<FConstructionSetData> ConstructionSetData = GetConstructionSetData(Context);
		const TConstArrayView<FVector3f> Positions = ClothFacade.GetSimPosition3D();
		const FSpringConstructionTools::FMesh Mesh{ Positions, ClothFacade.GetSimNormal(), ClothFacade.GetSimIndices3D() };
		constexpr bool bIsSameMesh = true;
		for (const FConstructionSetData& Data : ConstructionSetData)
		{
			TSet<int32> SourceSet;
			TSet<int32> TargetSet;
			const bool bHasSourceSelection = FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, Data.SourceSetName, ClothCollectionGroup::SimVertices3D, SourceSet);
			if (!bHasSourceSelection)
			{
				Context.Warning(
					FText::Format(
						LOCTEXT("CreateConstraints_SourceSelectionNotFound", "CreateConstraints : Source vertex selection '{0}' could not be found in the collection, skipping generation for this construction set"),
						FText::FromName(Data.SourceSetName)),
					this);
			}

			const bool bHasTargetSelection = FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, Data.TargetSetName, ClothCollectionGroup::SimFaces, TargetSet);
			if (!bHasTargetSelection)
			{
				Context.Warning(
					FText::Format(
						LOCTEXT("CreateConstraints_TargetSelectionNotFound", "CreateConstraints : Target face selection '{0}' could not be found in the collection, skipping generation for this construction set"),
						FText::FromName(Data.TargetSetName)),
					this);
			}

			if (bHasSourceSelection && bHasTargetSelection)
			{
				if (SourceSet.IsEmpty())
				{
					Context.Error(LOCTEXT("CreateConstraints_EmptySourceSet", "CreateConstraints : Source selection set is emnpty, skipping generation for this ConstructionSetData"), this);
					continue;
				}

				if (TargetSet.IsEmpty())
				{
					Context.Error(LOCTEXT("CreateConstraints_EmptyTargetSet", "CreateConstraints : Target selection set is emnpty, skipping generation for this ConstructionSetData"), this);
					continue;
				}

				switch (Data.ConstructionMethod)
				{
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::SourceToClosestTarget:
					FSpringConstructionTools::AppendVertexToClosestFace(SourceSet, TargetSet, Mesh, Mesh, bIsSameMesh, Constraints);
					break;

				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget:
					FSpringConstructionTools::AppendVertexToRayHitFace(SourceSet, TargetSet, Mesh, Mesh, Data.bFlipRayNormal, Data.MaxRayLength, bIsSameMesh, Constraints);
					break;
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::AllWithinRadius:
					FSpringConstructionTools::AppendVertexToFacesWithinRadius(SourceSet, TargetSet, Mesh, Mesh, Data.Radius, Data.DisableNeighborDistance, bIsSameMesh, Constraints);
					break;
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::Tetrahedralize:
					FSpringConstructionTools::AppendVertexToTetrahedralizedFaces(SourceSet, TargetSet, Mesh, Mesh, Data.bSkipZeroVolumeTets, bIsSameMesh, Constraints);
					break;
				default:
					checkNoEntry();
				}
			}
		}

		if (Constraints.IsEmpty())
		{
			Context.Error(LOCTEXT("CreateConstraints_NoConstrainsGenerated", "CreateConstraints : No constraints were generated"), this);
		}
		else
		{
			const FText InfoMessage = FText::Format(LOCTEXT("CreateConstraints_Report", "CreateConstraints : {0} constraints generated"), FText::AsNumber(Constraints.Num()));
			Context.Info(InfoMessage, this);
		}

		FSpringConstructionTools::ResolveVertexFacePairs(Constraints, Mesh, Mesh, SourceVertices, TargetVertices, TargetWeights);
		if (bUseThicknessMap)
		{
			TConstArrayView<float> ThicknessMap = ClothFacade.GetWeightMap(FName(*GetValue(Context, &Thickness.WeightMap)));
			const Chaos::Softs::FPBDFlatWeightMapView ThicknessView(Chaos::Softs::FSolverVec2(Thickness.Low, Thickness.High), ThicknessMap, ClothFacade.GetNumSimVertices3D());
			FSpringConstructionTools::CalculateRestLengthsFromThickness(ThicknessView, ThicknessView, SourceVertices, TargetVertices, TargetWeights, RestLengths);
		}
		else
		{
			FSpringConstructionTools::CalculateRestLengthsFromPositions(Positions, Positions, SourceVertices, TargetVertices, TargetWeights, RestLengthScale, RestLengths);
		}
	}
	else
	{
		Context.Error(LOCTEXT("CreateConstraints_InvalidFacades", "CreateConstraints : Cloth or Selection facade are invalid, this may be because the collection is empty"), this);
	}
}

#if WITH_EDITOR
bool FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::CanDebugDraw() const
{
	return true;
}

bool FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::CanDebugDrawViewMode(const FName& ViewModeName) const
{
	return ViewModeName == UE::Dataflow::FDataflowConstruction3DViewMode::Name || ViewModeName == UE::Chaos::ClothAsset::FCloth3DSimViewMode::Name;
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode_v2::DebugDraw(UE::Dataflow::FContext& Context, IDataflowDebugDrawInterface& DataflowRenderingInterface, const FDebugDrawParameters& DebugDrawParameters) const
{
	using namespace UE::Chaos::ClothAsset;

	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));
	const FCollectionClothConstFacade ClothFacade(ClothCollection);
	if (!ClothFacade.IsValid())
	{
		return;
	}
	const FSpringConstructionTools::FMesh Mesh{ ClothFacade.GetSimPosition3D(), ClothFacade.GetSimNormal(), ClothFacade.GetSimIndices3D() };

	for (int32 SetIndex = 0; SetIndex < ConstructionSets.Num(); ++SetIndex)
	{
		const FChaosClothAssetSimulationClothVertexFaceSpringConstructionSet& ConstructionSet = ConstructionSets[SetIndex];
		const bool bIsWithinRadius = ConstructionSet.ConstructionMethod == EChaosClothAssetClothVertexFaceSpringConstructionMethod::AllWithinRadius;
		const bool bIsRayIntersection = ConstructionSet.ConstructionMethod == EChaosClothAssetClothVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget;
		TSet<int32> SourceSet;
		if ((!bIsWithinRadius && !bIsRayIntersection) ||
			!FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, FName(GetValue(Context, GetSourceConnectionReference(SetIndex))), ClothCollectionGroup::SimVertices3D, SourceSet))
		{
			continue;
		}

		DataflowRenderingInterface.SetColor(FLinearColor::IntToDistinctColor(SetIndex));
		if (bIsWithinRadius)
		{
			FSpringConstructionTools::DebugDrawVertexToFacesWithinRadius(DataflowRenderingInterface, SourceSet, Mesh, ConstructionSet.Radius);
		}
		else
		{
			FSpringConstructionTools::DebugDrawVertexToRayHitFace(DataflowRenderingInterface, SourceSet, Mesh, ConstructionSet.bFlipRayNormal, ConstructionSet.MaxRayLength);
		}
	}
}
#endif // WITH_EDITOR

PRAGMA_DISABLE_DEPRECATION_WARNINGS  // Deprecated v1 node method definitions
FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::FChaosClothAssetSimulationClothVertexFaceSpringConfigNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FChaosClothAssetSimulationBaseConfigNode(InParam, InGuid)
	, GenerateConstraints(
		FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& Context)
			{
				CreateConstraints(Context);
			}))
{
	RegisterCollectionConnections();
	RegisterInputConnection(&Thickness.WeightMap)
		.SetCanHidePin(true)
		.SetPinIsHidden(true);
	// Start with one set of option pins.
	for (int32 Index = 0; Index < NumInitialConstructionSets; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialConstructionSets * 2); // Update NumRequiredInputs if you add more Inputs. This is used by Serialize.
}


TArray<UE::Dataflow::FPin> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::AddPins()
{
	const int32 Index = ConstructionSets.AddDefaulted();
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	{
		const FDataflowInput& Input = RegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() });
	}
	{
		const FDataflowInput& Input = RegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() });
	}
	return Pins;
}

TArray<UE::Dataflow::FPin> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::GetPinsToRemove() const
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	TArray<UE::Dataflow::FPin> Pins;
	Pins.Reserve(2);
	if (const FDataflowInput* const Input = FindInput(GetSourceConnectionReference(Index)))
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	if (const FDataflowInput* const Input = FindInput(GetTargetConnectionReference(Index)))
	{
		Pins.Emplace(UE::Dataflow::FPin{ UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() });
	}
	return Pins;
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = ConstructionSets.Num() - 1;
	check(ConstructionSets.IsValidIndex(Index));
	const FDataflowInput* const FirstInput = FindInput(GetSourceConnectionReference(Index));
	const FDataflowInput* const SecondInput = FindInput(GetTargetConnectionReference(Index));
	check(FirstInput || SecondInput);
	const bool bIsFirstInput = FirstInput && FirstInput->GetName() == Pin.Name;
	const bool bIsSecondInput = SecondInput && SecondInput->GetName() == Pin.Name;
	if ((bIsFirstInput && !SecondInput) || (bIsSecondInput && !FirstInput))
	{
		// Both inputs removed. Remove array index.
		ConstructionSets.SetNum(Index);
	}
	return Super::OnPinRemoved(Pin);
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::PostSerialize(const FArchive& Ar)
{
	// Restore the pins when re-loading so they can get properly reconnected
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
			FindOrRegisterInputArrayConnection(GetSourceConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
			FindOrRegisterInputArrayConnection(GetTargetConnectionReference(Index), GET_MEMBER_NAME_CHECKED(FChaosClothAssetConnectableIStringValue, StringValue));
		}

		if (Ar.IsTransacting())
		{
			const int32 OrigNumRegisteredInputs = GetNumInputs();
			check(OrigNumRegisteredInputs >= NumRequiredInputs + NumInitialConstructionSets * 2);
			const int32 OrigNumConstructionSets = ConstructionSets.Num();
			const int32 OrigNumRegisteredConstructionSets = (OrigNumRegisteredInputs - NumRequiredInputs) / 2;

			if (OrigNumRegisteredConstructionSets > OrigNumConstructionSets)
			{
				ensure(Ar.IsTransacting());
				// Temporarily expand ConstructionSets so we can get connection references.
				ConstructionSets.SetNum(OrigNumRegisteredConstructionSets);
				for (int32 Index = OrigNumConstructionSets; Index < ConstructionSets.Num(); ++Index)
				{
					UnregisterInputConnection(GetTargetConnectionReference(Index));
					UnregisterInputConnection(GetSourceConnectionReference(Index));
				}
				ConstructionSets.SetNum(OrigNumConstructionSets);
			}
		}
		else
		{
			ensureAlways(ConstructionSets.Num() * 2 + NumRequiredInputs == GetNumInputs());
		}
	}
}

UE::Dataflow::TConnectionReference<FString> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::GetSourceConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].SourceVertexSelection.StringValue, Index, &ConstructionSets };
}

UE::Dataflow::TConnectionReference<FString> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::GetTargetConnectionReference(int32 Index) const
{
	return { &ConstructionSets[Index].TargetFaceSelection.StringValue, Index, &ConstructionSets };
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::AddProperties(FPropertyHelper& PropertyHelper) const
{
	if (!bAppendToExisting)
	{
		if (bUseTetRepulsionConstraints)
		{
			PropertyHelper.SetProperty(this, &VertexFaceRepulsionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
			PropertyHelper.SetProperty(this, &VertexFaceMaxRepulsionIters, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
		}
		else
		{
			PropertyHelper.SetPropertyWeighted(this, &VertexFaceSpringExtensionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
			PropertyHelper.SetPropertyWeighted(this, &VertexFaceSpringCompressionStiffness, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
			PropertyHelper.SetPropertyWeighted(this, &VertexFaceSpringDamping, {}, Chaos::Softs::ECollectionPropertyFlags::Animatable);
		}
	}
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::EvaluateClothCollection(UE::Dataflow::FContext& Context, const TSharedRef<FManagedArrayCollection>& ClothCollection) const
{
	using namespace UE::Chaos::ClothAsset;
	Chaos::Softs::FEmbeddedSpringFacade SpringFacade(ClothCollection.Get(), ClothCollectionGroup::SimVertices3D);

	auto CheckVertexIndicesValidity = [](const TArray<TArray<int32>>& IndicesArray, const int32 VertexCount) -> bool
		{
			for (const TArray<int32>& Indices : IndicesArray)
			{
				for (const int32& Index : Indices)
				{
					if (Index < 0 || Index >= VertexCount)
					{
						return false;
					}
				}
			}
			return true;
		};

	FCollectionClothFacade ClothFacade(ClothCollection);
	if (ClothFacade.IsValid() && SpringFacade.IsValid())
	{
		const int32 NumConstraints = FMath::Min(SourceVertices.Num(), FMath::Min(TargetVertices.Num(), FMath::Min(TargetWeights.Num(), RestLengths.Num())));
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

		const bool bSourceIndicesAreValid = CheckVertexIndicesValidity(SourceIndicesArray, ClothFacade.GetNumSimVertices3D());
		if (!bSourceIndicesAreValid)
		{
			Context.Error(LOCTEXT("VertexFaceSpring_InvalidSourceIndices", "invalid source indices detected, ignoring constraints, please regenerate constraints as the topology of the sim mesh may have changed"), this);
			return;
		}

		const bool bTargetIndicesAreValid = CheckVertexIndicesValidity(TargetIndicesArray, ClothFacade.GetNumSimVertices3D());
		if (!bTargetIndicesAreValid)
		{
			Context.Error(LOCTEXT("VertexFaceSpring_InvalidTargetIndices", "invalid target indices detected, ignoring constraints, please regenerate constraints as the topology of the sim mesh may have changed"), this);
			return;
		}

		const FString ConstraintName = bUseTetRepulsionConstraints ? TEXT("VertexFaceRepulsionConstraint") : TEXT("VertexFaceSpringConstraint");

		// Try to find existing constraint of this type.
		bool bFound = false;
		for (int32 ConstraintIndex = 0; ConstraintIndex < SpringFacade.GetNumSpringConstraints(); ++ConstraintIndex)
		{
			Chaos::Softs::FEmbeddedSpringConstraintFacade SpringConstraintFacade = SpringFacade.GetSpringConstraint(ConstraintIndex);
			if (SpringConstraintFacade.GetConstraintEndPointNumIndices() == FUintVector2(1, 3) && SpringConstraintFacade.GetConstraintName() == ConstraintName)
			{
				if (bAppendToExisting)
				{
					SpringConstraintFacade.Append(
						TConstArrayView<TArray<int32>>(SourceIndicesArray),
						TConstArrayView<TArray<float>>(SourceWeightsArray),
						TConstArrayView<TArray<int32>>(TargetIndicesArray),
						TConstArrayView<TArray<float>>(TargetWeightsArray),
						TConstArrayView<float>(RestLengths.GetData(), NumConstraints));
				}
				else
				{
					SpringConstraintFacade.Initialize(FUintVector2(1, 3),
						TConstArrayView<TArray<int32>>(SourceIndicesArray),
						TConstArrayView<TArray<float>>(SourceWeightsArray),
						TConstArrayView<TArray<int32>>(TargetIndicesArray),
						TConstArrayView<TArray<float>>(TargetWeightsArray),
						TConstArrayView<float>(RestLengths.GetData(), NumConstraints),
						ConstraintName
					);
				}
				bFound = true;
				break;
			}
		}
		if (!bFound)
		{
			Chaos::Softs::FEmbeddedSpringConstraintFacade SpringConstraintFacade = SpringFacade.AddGetSpringConstraint();
			SpringConstraintFacade.Initialize(FUintVector2(1, 3),
				TConstArrayView<TArray<int32>>(SourceIndicesArray),
				TConstArrayView<TArray<float>>(SourceWeightsArray),
				TConstArrayView<TArray<int32>>(TargetIndicesArray),
				TConstArrayView<TArray<float>>(TargetWeightsArray),
				TConstArrayView<float>(RestLengths.GetData(), NumConstraints),
				ConstraintName
			);
		}
	}
}

TArray<FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::FConstructionSetData> FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::GetConstructionSetData(UE::Dataflow::FContext& Context) const
{
	TArray<FConstructionSetData> ConstructionSetData;
	ConstructionSetData.SetNumUninitialized(ConstructionSets.Num());
	for (int32 Index = 0; Index < ConstructionSets.Num(); ++Index)
	{
		ConstructionSetData[Index].SourceSetName = *GetValue(Context, GetSourceConnectionReference(Index));
		ConstructionSetData[Index].TargetSetName = *GetValue(Context, GetTargetConnectionReference(Index));
		ConstructionSetData[Index].ConstructionMethod = ConstructionSets[Index].ConstructionMethod;
		ConstructionSetData[Index].bFlipRayNormal = ConstructionSets[Index].bFlipRayNormal;
		ConstructionSetData[Index].MaxRayLength = ConstructionSets[Index].MaxRayLength;
		ConstructionSetData[Index].Radius = ConstructionSets[Index].Radius;
		ConstructionSetData[Index].DisableNeighborDistance = ConstructionSets[Index].DisableNeighborDistance;
		ConstructionSetData[Index].bSkipZeroVolumeTets = ConstructionSets[Index].bSkipZeroVolumeTets;
	}
	return ConstructionSetData;
}

void FChaosClothAssetSimulationClothVertexFaceSpringConfigNode::CreateConstraints(UE::Dataflow::FContext& Context)
{
	using namespace UE::Chaos::ClothAsset;
	FManagedArrayCollection InCollection = GetValue<FManagedArrayCollection>(Context, &Collection);
	const TSharedRef<FManagedArrayCollection> ClothCollection = MakeShared<FManagedArrayCollection>(MoveTemp(InCollection));

	FCollectionClothConstFacade ClothFacade(ClothCollection);
	FCollectionClothSelectionConstFacade SelectionFacade(ClothCollection);
	if (ClothFacade.IsValid() && SelectionFacade.IsValid())
	{
		TSet<FSpringConstructionTools::FVertexFacePair> Constraints;
		const TArray<FConstructionSetData> ConstructionSetData = GetConstructionSetData(Context);
		const TConstArrayView<FVector3f> Positions = ClothFacade.GetSimPosition3D();
		const FSpringConstructionTools::FMesh Mesh{ Positions, ClothFacade.GetSimNormal(), ClothFacade.GetSimIndices3D() };
		constexpr bool bIsSameMesh = true;
		for (const FConstructionSetData& Data : ConstructionSetData)
		{
			TSet<int32> SourceSet;
			TSet<int32> TargetSet;
			if (FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, Data.SourceSetName, ClothCollectionGroup::SimVertices3D, SourceSet)
				&& FClothGeometryTools::ConvertSelectionToNewGroupType(ClothCollection, Data.TargetSetName, ClothCollectionGroup::SimFaces, TargetSet))
			{
				if (SourceSet.IsEmpty() || TargetSet.IsEmpty())
				{
					continue;
				}

				switch (Data.ConstructionMethod)
				{
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::SourceToClosestTarget:
					FSpringConstructionTools::AppendVertexToClosestFace(SourceSet, TargetSet, Mesh, Mesh, bIsSameMesh, Constraints);
					break;

				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::SourceToRayIntersectionTarget:
					FSpringConstructionTools::AppendVertexToRayHitFace(SourceSet, TargetSet, Mesh, Mesh, Data.bFlipRayNormal, Data.MaxRayLength, bIsSameMesh, Constraints);
					break;
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::AllWithinRadius:
					FSpringConstructionTools::AppendVertexToFacesWithinRadius(SourceSet, TargetSet, Mesh, Mesh, Data.Radius, Data.DisableNeighborDistance, bIsSameMesh, Constraints);
					break;
				case EChaosClothAssetClothVertexFaceSpringConstructionMethod::Tetrahedralize:
					FSpringConstructionTools::AppendVertexToTetrahedralizedFaces(SourceSet, TargetSet, Mesh, Mesh, Data.bSkipZeroVolumeTets, bIsSameMesh, Constraints);
					break;
				default:
					checkNoEntry();
				}
			}
		}

		FSpringConstructionTools::ResolveVertexFacePairs(Constraints, Mesh, Mesh, SourceVertices, TargetVertices, TargetWeights);
		if (bUseThicknessMap)
		{
			TConstArrayView<float> ThicknessMap = ClothFacade.GetWeightMap(FName(*GetValue(Context, &Thickness.WeightMap)));
			const Chaos::Softs::FPBDFlatWeightMapView ThicknessView(Chaos::Softs::FSolverVec2(Thickness.Low, Thickness.High), ThicknessMap, ClothFacade.GetNumSimVertices3D());
			FSpringConstructionTools::CalculateRestLengthsFromThickness(ThicknessView, ThicknessView, SourceVertices, TargetVertices, TargetWeights, RestLengths);
		}
		else
		{
			FSpringConstructionTools::CalculateRestLengthsFromPositions(Positions, Positions, SourceVertices, TargetVertices, TargetWeights, RestLengthScale, RestLengths);
		}
	}
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

#undef LOCTEXT_NAMESPACE
