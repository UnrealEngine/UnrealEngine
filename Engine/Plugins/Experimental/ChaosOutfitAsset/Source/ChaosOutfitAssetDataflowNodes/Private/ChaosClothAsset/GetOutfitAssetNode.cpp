// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/GetOutfitAssetNode.h"
#include "ChaosClothAsset/OutfitAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GetOutfitAssetNode)

#define LOCTEXT_NAMESPACE "ChaosGetOutfitAssetNode"

FChaosGetOutfitAssetNode::FChaosGetOutfitAssetNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterOutputConnection(&OutfitAsset);
}

void FChaosGetOutfitAssetNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA<TObjectPtr<const UChaosOutfitAsset>>(&OutfitAsset))
	{
		SetValue(Context, OutfitAsset, &OutfitAsset);
	}
}

#undef LOCTEXT_NAMESPACE
