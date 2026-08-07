// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinitionDefault.h"
#include "Chaos/CacheCollection.h"

#include "AssetDefinition_ChaosCacheCollection.generated.h"

UCLASS()
class UAssetDefinition_ChaosCacheCollection : public UAssetDefinitionDefault
{
	GENERATED_BODY()
public:
	//~ Begin UAssetDefinition
	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual FText GetAssetDescription(const FAssetData& AssetData) const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
	//~ End UAssetDefinition
};
