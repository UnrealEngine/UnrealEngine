// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowNodes/DeformableAssetTerminalNode.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothCollectionGroup.h"
#include "ChaosClothAsset/ClothGeometryTools.h"
#include "ChaosClothAsset/CollectionClothFacade.h"
#include "ChaosClothAsset/CollectionClothSelectionFacade.h"
//#include "Animation/Skeleton.h"
#include "Chaos/CollectionEmbeddedSpringConstraintFacade.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Dataflow/DataflowInputOutput.h"
//#include "Engine/SkinnedAssetCommon.h"
//#include "Materials/Material.h"
//#include "PhysicsEngine/PhysicsAsset.h"

#if WITH_EDITOR
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowSchema.h"
#include "EdGraph/EdGraphPin.h"
#include "UObject/UObjectIterator.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableAssetTerminalNode)

#define LOCTEXT_NAMESPACE "ChaosDeformableAssetTerminalNode"

namespace UE::Chaos::Deformable::Private
{
	using namespace UE::Chaos::ClothAsset;
	uint32 CalculateDeformableAssetChecksum(const TArray<TSharedRef<const FManagedArrayCollection>>& InClothCollections)
	{
		uint32 Checksum = 0;
		for (const TSharedRef<const FManagedArrayCollection>& ClothCollection : InClothCollections)
		{
			constexpr bool bIncludeWeightMapsTrue = true; // Currently, editing weight maps is destructive
			FCollectionClothConstFacade Cloth(ClothCollection);
			if (Cloth.HasValidRenderData())  // The cloth collection must at least have a render mesh
			{
				Checksum = Cloth.CalculateTypeHash(bIncludeWeightMapsTrue, Checksum);

				const TArray<FName> GroupNames = ClothCollection->GroupNames();
				for (const FName& GroupName : GroupNames)
				{
					Checksum = Cloth.CalculateUserDefinedAttributesTypeHash<int32>(GroupName, Checksum);
					Checksum = Cloth.CalculateUserDefinedAttributesTypeHash<float>(GroupName, Checksum);
					Checksum = Cloth.CalculateUserDefinedAttributesTypeHash<FVector3f>(GroupName, Checksum);
				}
			}
			FCollectionClothSelectionConstFacade Selection(ClothCollection);
			if (Selection.IsValid())
			{
				// Just checksum the sets that are SimVertex3D and SimFace sets since those are the only ones we care about right now
				const TArray<FName> SelectionNames = Selection.GetNames();
				for (const FName& SelectionName : SelectionNames)
				{
					const FName SelectionGroup = Selection.GetSelectionGroup(SelectionName);
					if (SelectionGroup == ClothCollectionGroup::SimVertices3D ||
						SelectionGroup == ClothCollectionGroup::SimFaces)
					{
						const TArray<int32> SelectionAsArray = Selection.GetSelectionSet(SelectionName).Array();
						Checksum = HashCombineFast(Checksum, GetTypeHash(SelectionName));
						Checksum = GetArrayHash(SelectionAsArray.GetData(), SelectionAsArray.Num(), Checksum);
					}
				}
			}
			const ::Chaos::Softs::FEmbeddedSpringFacade SpringFacade(const_cast<const FManagedArrayCollection&>(ClothCollection.Get()), ClothCollectionGroup::SimVertices3D);
			if (SpringFacade.IsValid())
			{
				Checksum = SpringFacade.CalculateTypeHash(Checksum);
			}
		}
		return Checksum;
	}

	// Compare everything but property values, so constraint edits and future non-property data force a rebuild
	bool AreNonPropertyAttributesEqual(const FManagedArrayCollection& Collection0, const FManagedArrayCollection& Collection1)
	{
		// Group names match the Chaos::Softs property facade internals (PropertyFacadeNames is private to it)
		static const FName PropertyGroup("Property");
		static const FName PropertyGlobalGroup("PropertyGlobal");
		FManagedArrayCollection Copy0 = Collection0;
		FManagedArrayCollection Copy1 = Collection1;
		for (const FName& Group : { PropertyGroup, PropertyGlobalGroup })
		{
			if (Copy0.HasGroup(Group))
			{
				Copy0.RemoveGroup(Group);
			}
			if (Copy1.HasGroup(Group))
			{
				Copy1.RemoveGroup(Group);
			}
		}
		return Copy0 == Copy1;
	}

	// Per-LOD wrapper; the facade helper compares one collection pair
	bool ArePropertiesPreserved(const TArray<TSharedRef<const FManagedArrayCollection>>& CollectionsA, const TArray<TSharedRef<const FManagedArrayCollection>>& CollectionsB, bool& bOutNeedsReset)
	{
		bOutNeedsReset = false;
		if (CollectionsA.Num() != CollectionsB.Num())
		{
			return false;
		}
		for (int32 LODIndex = 0; LODIndex < CollectionsA.Num(); ++LODIndex)
		{
			bool bLODNeedsReset = false;
			const ::Chaos::Softs::FCollectionPropertyConstFacade PropertyA(CollectionsA[LODIndex].ToSharedPtr());
			const ::Chaos::Softs::FCollectionPropertyConstFacade PropertyB(CollectionsB[LODIndex].ToSharedPtr());
			if (!::Chaos::Softs::FCollectionPropertyConstFacade::ArePropertiesPreserved(PropertyA, PropertyB, bLODNeedsReset))
			{
				return false;
			}
			bOutNeedsReset |= bLODNeedsReset;  // Keep scanning: a later LOD can still fail the layout match
		}
		return true;
	}
}

FDeformableAssetTerminalNode::FDeformableAssetTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
	, Refresh(FDataflowFunctionProperty::FDelegate::CreateLambda([this](UE::Dataflow::FContext& /*Context*/)
	{
		bClothCollectionChecksumValid = false;
#if WITH_EDITOR
		HealPhantomConnections();
#endif
	}))
{
	RegisterInputConnection(&DeformableCollections);
	// Start with Lod0
	for (int32 Index = 0; Index < NumInitialAssets; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialAssets);  // Update NumRequiredInputs if you add more Inputs. This is used by Serialize.
}

UClass* FDeformableAssetTerminalNode::GetAssetClass() const
{
	return UDeformableAsset::StaticClass();
}

void FDeformableAssetTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	// Resolve wildcard input pins so the any-type GetValue visitor finds a matching policy.
	for (int32 AssetIndex = 0; AssetIndex < Assets.Num(); ++AssetIndex)
	{
		FDataflowInput* MutableInput = const_cast<FDataflowInput*>(FindInput(GetConnectionReference(AssetIndex)));
		if (MutableInput && MutableInput->IsAnyType() && !MutableInput->HasConcreteType())
		{
			if (FDataflowOutput* Output = MutableInput->GetConnection())
			{
				if (Output->HasConcreteType())
				{
					MutableInput->SetConcreteType(Output->GetType());
				}
			}
#if WITH_EDITOR
			else
			{
				HealPhantomConnections();
				break;
			}
#endif
		}
	}

	if (UDeformableAsset* DeformableAsset = Cast<UDeformableAsset>(Asset.Get()))
	{
		using namespace UE::Chaos::Deformable;

		// A cleared context invalidates any cached checksum
		if (Context.IsEmpty())
		{
			bClothCollectionChecksumValid = false;
		}

		TArray<TObjectPtr<UObject>> InAssets;
		for (int32 AssetIndex = 0; AssetIndex < Assets.Num(); ++AssetIndex)
		{
			FDeformableSupportedAssetOrArrayType InAsset = GetValue(Context, GetConnectionReference(AssetIndex));
			if (!InAsset.IsArray())
			{
				if (TObjectPtr<UChaosClothAssetBase> InClothAssetBase = InAsset.Get<UChaosClothAssetBase>())
				{
					InAssets.Add(InClothAssetBase);
				}
				else if (TObjectPtr<UFleshAsset> InFleshAsset = InAsset.Get<UFleshAsset>())
				{
					InAssets.Add(InFleshAsset);
				}
				else if (TObjectPtr<UDeformableAsset> InDeformableAsset = InAsset.Get<UDeformableAsset>())
				{
					InAssets.Add(InDeformableAsset);
				}
			}
			else
			{
				const TArray<TObjectPtr<UChaosClothAssetBase>>& InClothAssetBaseArray = InAsset.GetArray<UChaosClothAssetBase>();
				for (int32 ElementIndex = 0; ElementIndex < InClothAssetBaseArray.Num(); ++ElementIndex)
				{
					InAssets.Add(InClothAssetBaseArray[ElementIndex]);
				}
				const TArray<TObjectPtr<UFleshAsset>>& InFleshAssetArray = InAsset.GetArray<UFleshAsset>();
				for (int32 ElementIndex = 0; ElementIndex < InFleshAssetArray.Num(); ++ElementIndex)
				{
					InAssets.Add(InFleshAssetArray[ElementIndex]);
				}
				const TArray<TObjectPtr<UDeformableAsset>>& InDeformableAssetArray = InAsset.GetArray<UDeformableAsset>();
				for (int32 ElementIndex = 0; ElementIndex < InDeformableAssetArray.Num(); ++ElementIndex)
				{
					InAssets.Add(InDeformableAssetArray[ElementIndex]);
				}
			}
		}

		TArray<FManagedArrayCollection> InDeformableCollections = GetValue(Context, &DeformableCollections);

		// Only all-cloth inputs can take the properties-only fast path (flesh/nested pieces aren't covered by the checksum)
		bool bAllClothInputs = InAssets.Num() > 0;
		TArray<TArray<TSharedRef<const FManagedArrayCollection>>> NewPieceCollections;
		for (const TObjectPtr<UObject>& InAsset : InAssets)
		{
			const UChaosClothAssetBase* const InClothAssetBase = Cast<UChaosClothAssetBase>(InAsset);
			if (!InClothAssetBase)
			{
				bAllClothInputs = false;
				break;
			}
			for (int32 ModelIndex = 0; ModelIndex < InClothAssetBase->GetNumSimulationModels(); ++ModelIndex)
			{
				NewPieceCollections.Add(InClothAssetBase->GetCollections(ModelIndex));
			}
		}

		TArray<TSharedRef<const FManagedArrayCollection>> AllInputCollections;
		if (bAllClothInputs)
		{
			for (const TArray<TSharedRef<const FManagedArrayCollection>>& ModelCollections : NewPieceCollections)
			{
				AllInputCollections.Append(ModelCollections);
			}
		}

		const uint32 PreviousChecksum = ClothColllectionChecksum;
		const FName AssetName(*DeformableAsset->GetPathName());
		const bool bPreviousChecksumValid = bClothCollectionChecksumValid && ClothCollectionChecksumAssetName == AssetName;
		ClothColllectionChecksum = bAllClothInputs ? Private::CalculateDeformableAssetChecksum(AllInputCollections) : 0;
		bClothCollectionChecksumValid = bAllClothInputs && AllInputCollections.Num() > 0;
		ClothCollectionChecksumAssetName = AssetName;

		if (bClothCollectionChecksumValid && bPreviousChecksumValid && PreviousChecksum == ClothColllectionChecksum &&
			DeformableAsset->GetNumSimulationModels() == NewPieceCollections.Num())
		{
			// Geometry unchanged: skip the rebuild when only animatable property values changed
			bool bNeedsReset = false;
			bool bPropertiesPreserved = true;
			for (int32 ModelIndex = 0; bPropertiesPreserved && ModelIndex < NewPieceCollections.Num(); ++ModelIndex)
			{
				bool bModelNeedsReset = false;
				bPropertiesPreserved = Private::ArePropertiesPreserved(NewPieceCollections[ModelIndex], DeformableAsset->GetCollections(ModelIndex), bModelNeedsReset);
				bNeedsReset |= bModelNeedsReset;
			}
			if (bPropertiesPreserved)
			{
				// Element-wise, size-gated: resolution is positional, so a different LOD count means a full rebuild
				const TArray<TSharedRef<const FManagedArrayCollection>>& OldDeformableCollections = DeformableAsset->GetDeformableCollections();
				bPropertiesPreserved = InDeformableCollections.Num() == OldDeformableCollections.Num();
				for (int32 LODIndex = 0; bPropertiesPreserved && LODIndex < InDeformableCollections.Num(); ++LODIndex)
				{
					const TSharedRef<const FManagedArrayCollection> NewDeformableCollection = MakeShared<FManagedArrayCollection>(InDeformableCollections[LODIndex]);
					bool bSolverNeedsReset = false;
					const ::Chaos::Softs::FCollectionPropertyConstFacade NewProperties(NewDeformableCollection.ToSharedPtr());
					const ::Chaos::Softs::FCollectionPropertyConstFacade OldProperties(OldDeformableCollections[LODIndex].ToSharedPtr());
					bPropertiesPreserved =
						::Chaos::Softs::FCollectionPropertyConstFacade::ArePropertiesPreserved(NewProperties, OldProperties, bSolverNeedsReset) &&
						Private::AreNonPropertyAttributesEqual(*NewDeformableCollection, *OldDeformableCollections[LODIndex]);
					bNeedsReset |= bSolverNeedsReset;
				}
			}

			// Non animatable changes can affect Build-derived state (e.g. physics assets), so they take the full rebuild
			if (bPropertiesPreserved && !bNeedsReset &&
				DeformableAsset->UpdateCollectionProperties(MoveTemp(InDeformableCollections), NewPieceCollections))
			{
				// Asset must be resaved
				DeformableAsset->MarkPackageDirty();
				return;
			}
		}

		//Set Deformable Collections
		//Note: this needs to be before Build() so that the rebuilt component can access the updated collections.
		DeformableAsset->SetDeformableCollections(MoveTemp(InDeformableCollections));

		DeformableAsset->Build(InAssets);

		// Asset must be resaved
		DeformableAsset->MarkPackageDirty();
	}
}

TArray<UE::Dataflow::FPin> FDeformableAssetTerminalNode::AddPins()
{
	const int32 Index = Assets.AddDefaulted();
	const FDataflowInput& Input = RegisterInputArrayConnection(GetConnectionReference(Index));
	return { { UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() } };
}

TArray<UE::Dataflow::FPin> FDeformableAssetTerminalNode::GetPinsToRemove() const
{
	const int32 Index = Assets.Num() - 1;
	check(Assets.IsValidIndex(Index));
	if (const FDataflowInput* const Input = FindInput(GetConnectionReference(Index)))
	{
		return { { UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() } };
	}
	return Super::GetPinsToRemove();
}

void FDeformableAssetTerminalNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = Assets.Num() - 1;
	check(Assets.IsValidIndex(Index));
#if DO_CHECK
	const FDataflowInput* const Input = FindInput(GetConnectionReference(Index));
	check(Input);
	check(Input->GetName() == Pin.Name);
	check(Input->GetType() == Pin.Type);
#endif
	Assets.SetNum(Index);

	return Super::OnPinRemoved(Pin);
}

UE::Dataflow::TConnectionReference<FDeformableSupportedAssetOrArrayAnyType> FDeformableAssetTerminalNode::GetConnectionReference(int32 Index) const
{
	return { &Assets[Index], Index, &Assets };
}

void FDeformableAssetTerminalNode::PostSerialize(const FArchive& Ar)
{
	// because we add pins we need to make sure we restore them when loading
	// to make sure they can get properly reconnected

	if (Ar.IsLoading())
	{
		if (Assets.Num() < NumInitialAssets)
		{
			Assets.SetNum(NumInitialAssets);  // In case the FManagedArrayCollection wasn't serialized with the node (pre the WithSerializer trait)
		}
		for (int32 Index = 0; Index < NumInitialAssets; ++Index)
		{
			check(FindInput(GetConnectionReference(Index)));
		}

		for (int32 Index = NumInitialAssets; Index < Assets.Num(); ++Index)
		{
			FindOrRegisterInputArrayConnection(GetConnectionReference(Index));
		}
		if (Ar.IsTransacting())
		{
			const int32 OrigNumRegisteredInputs = GetNumInputs();
			check(OrigNumRegisteredInputs >= NumRequiredInputs + NumInitialAssets);
			const int32 OrigNumCollections = Assets.Num();
			const int32 OrigNumRegisteredCollections = (OrigNumRegisteredInputs - NumRequiredInputs);
			if (OrigNumRegisteredCollections > OrigNumCollections)
			{
				// Inputs have been removed.
				// Temporarily expand Collections so we can get connection references.
				Assets.SetNum(OrigNumRegisteredCollections);
				for (int32 Index = OrigNumCollections; Index < Assets.Num(); ++Index)
				{
					UnregisterInputConnection(GetConnectionReference(Index));
				}
				Assets.SetNum(OrigNumCollections);
			}
		}
		else
		{
			ensureAlways(Assets.Num() + NumRequiredInputs == GetNumInputs());
		}
	}
}

#if WITH_EDITOR
void FDeformableAssetTerminalNode::HealPhantomConnections() const
{
	TSharedPtr<UE::Dataflow::FGraph> Graph = GetDataflowGraph();
	if (!Graph)
	{
		return;
	}
	UDataflow* OwningAsset = nullptr;
	UDataflowEdNode* OurEdNode = nullptr;
	for (TObjectIterator<UDataflow> It; It; ++It)
	{
		if (It->GetDataflowGraph().Get() == Graph.Get())
		{
			OwningAsset = *It;
			OurEdNode = OwningAsset->FindEdNodeByDataflowNodeGuid(GetGuid());
			break;
		}
	}
	if (!OurEdNode || !OwningAsset)
	{
		return;
	}

	bool bAnyHealed = false;
	for (int32 AssetIndex = 0; AssetIndex < Assets.Num(); ++AssetIndex)
	{
		FDataflowInput* InputConn = const_cast<FDataflowInput*>(FindInput(GetConnectionReference(AssetIndex)));
		if (!InputConn || InputConn->GetConnection())
		{
			continue;
		}
		UEdGraphPin* InputPin = OurEdNode->FindPin(InputConn->GetName(), EEdGraphPinDirection::EGPD_Input);
		if (!InputPin || InputPin->LinkedTo.Num() == 0 || !InputPin->LinkedTo[0])
		{
			continue;
		}
		UEdGraphPin* PeerOutputPin = InputPin->LinkedTo[0];
		UDataflowEdNode* PeerEdNode = Cast<UDataflowEdNode>(PeerOutputPin->GetOwningNode());
		if (!PeerEdNode)
		{
			continue;
		}
		TSharedPtr<FDataflowNode> PeerNode = PeerEdNode->GetDataflowNode();
		if (!PeerNode)
		{
			continue;
		}
		FDataflowOutput* PeerOutput = PeerNode->FindOutput(PeerOutputPin->GetFName());
		if (!PeerOutput)
		{
			continue;
		}
		if (Graph->Connect(*PeerOutput, *InputConn))
		{
			bAnyHealed = true;
		}
	}
	if (bAnyHealed)
	{
		OwningAsset->RefreshEdNodeByGuid(GetGuid());
	}
}
#endif

#undef LOCTEXT_NAMESPACE
