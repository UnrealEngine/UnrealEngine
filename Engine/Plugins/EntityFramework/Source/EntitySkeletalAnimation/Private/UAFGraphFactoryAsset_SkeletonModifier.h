// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "InterfaceInstance.h"
#include "Graph/AnimGraphReference.h"
#include "UAF/UAFAssetData.h"
#include "UAFGraphFactoryAsset_SkeletonModifier.generated.h"

namespace verse
{
class modifier;
}

USTRUCT(DisplayName="modifier(skeleton)", meta=(Hidden))
struct FUAFGraphFactoryAsset_SkeletonModifier : public FUAFGraphFactoryAsset
{
	GENERATED_BODY()

	FUAFGraphFactoryAsset_SkeletonModifier() = default;
	explicit FUAFGraphFactoryAsset_SkeletonModifier(TInterfaceInstance<verse::modifier> InModifier) 
		: ModifierObject(InModifier.GetObject()) 
	{}

	// FUAFAssetData interface
	virtual bool CompareAsset(const TConstStructView<FUAFAssetData>& Other) const override;
	virtual uint32 GetAssetTypeHash() const override;
	virtual bool Validate() const override { return ModifierObject.Get() != nullptr; }

	UPROPERTY()
	TWeakObjectPtr<UObject> ModifierObject;
};

