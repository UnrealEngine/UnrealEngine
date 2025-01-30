// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/OutfitAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAsset)

UChaosOutfitAsset::UChaosOutfitAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	DataflowInstance.SetDataflowTerminal(TEXT("OutfitAssetTerminal"));
}

UChaosOutfitAsset::UChaosOutfitAsset(FVTableHelper& Helper)
	: Super(Helper)
{
}

UChaosOutfitAsset::~UChaosOutfitAsset() = default;

