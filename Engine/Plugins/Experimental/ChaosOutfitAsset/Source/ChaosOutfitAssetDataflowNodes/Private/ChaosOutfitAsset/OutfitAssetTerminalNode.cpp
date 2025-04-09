// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/OutfitAssetTerminalNode.h"
#include "ChaosOutfitAsset/OutfitAsset.h"
#include "Dataflow/DataflowInputOutput.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAssetTerminalNode)

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetTerminalNode"

FChaosOutfitAssetTerminalNode::FChaosOutfitAssetTerminalNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowTerminalNode(InParam, InGuid)
{
	RegisterInputConnection(&Outfit);
}

void FChaosOutfitAssetTerminalNode::SetAssetValue(TObjectPtr<UObject> Asset, UE::Dataflow::FContext& Context) const
{
	if (UChaosOutfitAsset* const OutfitAsset = Cast<UChaosOutfitAsset>(Asset.Get()))
	{
		const TObjectPtr<const UChaosOutfit>& InOutfit = GetValue(Context, &Outfit);

		// Build the asset
		OutfitAsset->Build(InOutfit);

		// Asset must be resaved
		OutfitAsset->MarkPackageDirty();
	}
}

#undef LOCTEXT_NAMESPACE
