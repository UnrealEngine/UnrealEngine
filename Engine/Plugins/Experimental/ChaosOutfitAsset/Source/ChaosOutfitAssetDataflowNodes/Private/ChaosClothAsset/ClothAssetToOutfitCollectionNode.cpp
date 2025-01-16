// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetToOutfitCollectionNode.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetToOutfitCollectionNode)

#define LOCTEXT_NAMESPACE "ChaosClothAssetToOutfitCollectionNode"

FChaosClothAssetToOutfitCollectionNode::FChaosClothAssetToOutfitCollectionNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterOutputConnection(&Collection, &Collection);

	for (int32 Index = 0; Index < NumInitialClothAssets; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialClothAssets);  // Update NumRequiredInputs when adding inputs (used by Serialize)
}

void FChaosClothAssetToOutfitCollectionNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<FManagedArrayCollection>(&Collection))
	{
		const FManagedArrayCollection& OutfitCollection = GetValue(Context, &Collection);
		// TODO: Add assets into the OutfitCollection using an outfit facade

		SetValue(Context, OutfitCollection, &Collection);
	}
}

UE::Dataflow::TConnectionReference<TObjectPtr<const UChaosClothAsset>> FChaosClothAssetToOutfitCollectionNode::GetConnectionReference(int32 Index) const
{
	return { &ClothAssets[Index], Index, &ClothAssets };
}

TArray<UE::Dataflow::FPin> FChaosClothAssetToOutfitCollectionNode::AddPins()
{
	const int32 Index = ClothAssets.AddDefaulted();
	const FDataflowInput& Input = RegisterInputArrayConnection(GetConnectionReference(Index));
	return { { UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() } };
}

TArray<UE::Dataflow::FPin> FChaosClothAssetToOutfitCollectionNode::GetPinsToRemove() const
{
	const int32 Index = ClothAssets.Num() - 1;
	check(ClothAssets.IsValidIndex(Index));
	if (const FDataflowInput* const Input = FindInput(GetConnectionReference(Index)))
	{
		return { { UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() } };
	}
	return Super::GetPinsToRemove();
}

void FChaosClothAssetToOutfitCollectionNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = ClothAssets.Num() - 1;
	check(ClothAssets.IsValidIndex(Index));
#if DO_CHECK
	const FDataflowInput* const Input = FindInput(GetConnectionReference(Index));
	check(Input);
	check(Input->GetName() == Pin.Name);
	check(Input->GetType() == Pin.Type);
#endif
	ClothAssets.SetNum(Index);

	return Super::OnPinRemoved(Pin);
}

void FChaosClothAssetToOutfitCollectionNode::PostSerialize(const FArchive& Ar)
{
	// Added pins need to be restored when loading to make sure they get reconnected
	if (Ar.IsLoading())
	{
		if (ClothAssets.Num() < NumInitialClothAssets)
		{
			ClothAssets.SetNum(NumInitialClothAssets);  // In case the FManagedArrayCollection wasn't serialized with the node (pre the WithSerializer trait)
		}
		for (int32 Index = 0; Index < NumInitialClothAssets; ++Index)
		{
			check(FindInput(GetConnectionReference(Index)));
		}

		for (int32 Index = NumInitialClothAssets; Index < ClothAssets.Num(); ++Index)
		{
			FindOrRegisterInputArrayConnection(GetConnectionReference(Index));
		}
		if (Ar.IsTransacting())
		{
			const int32 OrigNumRegisteredInputs = GetNumInputs();
			check(OrigNumRegisteredInputs >= NumRequiredInputs + NumInitialClothAssets);
			const int32 OrigNumClothAssets = ClothAssets.Num();
			const int32 OrigNumRegisteredClothAssets = (OrigNumRegisteredInputs - NumRequiredInputs);
			if (OrigNumRegisteredClothAssets > OrigNumClothAssets)
			{
				// Inputs have been removed, temporarily expand ClothAssets so we can get connection references
				ClothAssets.SetNum(OrigNumRegisteredClothAssets);
				for (int32 Index = OrigNumClothAssets; Index < ClothAssets.Num(); ++Index)
				{
					UnregisterInputConnection(GetConnectionReference(Index));
				}
				ClothAssets.SetNum(OrigNumClothAssets);
			}
		}
		else
		{
			ensureAlways(ClothAssets.Num() + NumRequiredInputs == GetNumInputs());
		}
	}
}

#undef LOCTEXT_NAMESPACE
