// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialAggregate.h"
#include "AssetDefinitionDefault.h"

#include "AssetDefinition_MaterialAggregate.generated.h"

UCLASS()
class UAssetDefinition_MaterialAggregate : public UAssetDefinitionDefault
{
	GENERATED_BODY()

public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_MaterialAggregate", "Material Aggregate"); }
	virtual FLinearColor GetAssetColor() const override { return FLinearColor(FColor(0, 192, 0)); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return UMaterialAggregate::StaticClass(); }
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const auto Categories = { FAssetCategoryPath(EAssetCategoryPaths::Material, NSLOCTEXT("Material", "MaterialAssetSubMenu_Advanced", "Advanced"), ECategoryMenuType::Section) };
		return Categories;
	}
	// UAssetDefinition End
};
