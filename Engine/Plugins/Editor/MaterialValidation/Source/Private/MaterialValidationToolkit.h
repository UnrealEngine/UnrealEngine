// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetDefinitionDefault.h"
#include "MaterialValidationToolkit.generated.h"

/** UMaterialValidationGroup asset definition including editor toolkit setup. */
UCLASS()
class UAssetDefinition_MaterialValidationGroup : public UAssetDefinitionDefault
{
	GENERATED_BODY()

	virtual FText GetAssetDisplayName() const override;
	virtual FLinearColor GetAssetColor() const override;
	virtual TSoftClassPtr<UObject> GetAssetClass() const override;
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override;
	virtual EAssetCommandResult OpenAssets(const FAssetOpenArgs& OpenArgs) const override;
};

/** Enumeration of material instance property types used to filter editor toolkit tables. */
UENUM()
enum class EMaterialInstanceColumnType
{
	Default,
	StaticProperty,
	UsageFlag,
	StaticSwitch,
	ComponentMask,
	Count
};
