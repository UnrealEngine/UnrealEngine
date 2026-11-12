// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/Object.h"
#include "AutoRTFMAssetRegistryTestAsset.generated.h"

UCLASS()
class UAutoRTFMAssetRegistryTestAsset : public UObject
{
	GENERATED_BODY()

public:
	// Deliberately contribute no custom tags: the test exercises AssetRegistry's skip-class lock,
	// rather than behavior associated with an arbitrary asset type's tags.
	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override {}
};
