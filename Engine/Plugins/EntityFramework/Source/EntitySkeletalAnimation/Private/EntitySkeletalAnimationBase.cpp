// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimationBase.h"

bool FUAFGraphFactoryAsset_EntitySkeletalAnimationBase::CompareAsset(const TConstStructView<FUAFAssetData>& Other) const
{
	const FUAFGraphFactoryAsset_EntitySkeletalAnimationBase* OtherAsset = Other.GetPtr<FUAFGraphFactoryAsset_EntitySkeletalAnimationBase>();
	return OtherAsset != nullptr && OtherAsset->ModifierObject == ModifierObject;
}

uint32 FUAFGraphFactoryAsset_EntitySkeletalAnimationBase::GetAssetTypeHash() const
{
	return ::GetTypeHash(ModifierObject);
}

