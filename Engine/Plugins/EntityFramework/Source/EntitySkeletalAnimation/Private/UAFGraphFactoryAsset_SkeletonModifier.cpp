// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFGraphFactoryAsset_SkeletonModifier.h"
#include "VerseModifier.h"

bool FUAFGraphFactoryAsset_SkeletonModifier::CompareAsset(const TConstStructView<FUAFAssetData>& Other) const
{
	const FUAFGraphFactoryAsset_SkeletonModifier* OtherAsset = Other.GetPtr<FUAFGraphFactoryAsset_SkeletonModifier>();
	return OtherAsset != nullptr && OtherAsset->ModifierObject == ModifierObject;
}

uint32 FUAFGraphFactoryAsset_SkeletonModifier::GetAssetTypeHash() const
{
	return ::GetTypeHash(ModifierObject);
}