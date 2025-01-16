// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/OutfitAssetTerminalNode.h"
#include "ChaosClothAsset/OutfitAsset.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAssetTerminalNode)

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetTerminalNode"

FChaosOutfitAssetTerminalNode::FChaosOutfitAssetTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
}

void FChaosOutfitAssetTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	if (UChaosOutfitAsset* const OutfitAsset = Cast<UChaosOutfitAsset>(Asset.Get()))
	{
		const FManagedArrayCollection& OutfitCollection = GetValue(Context, &Collection);
		// TODO: Process the Outfit Collection 

		// Rebuild the asset static data
		OutfitAsset->Build();

		// Asset must be resaved
		OutfitAsset->MarkPackageDirty();
	}
}

#undef LOCTEXT_NAMESPACE
