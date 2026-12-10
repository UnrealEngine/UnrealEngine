// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_WidgetBlueprintGeneratedClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_WidgetBlueprintGeneratedClass)

#define LOCTEXT_NAMESPACE "AssetTypeActions"

UAssetDefinition_WidgetBlueprintGeneratedClass::UAssetDefinition_WidgetBlueprintGeneratedClass() = default;

UAssetDefinition_WidgetBlueprintGeneratedClass::~UAssetDefinition_WidgetBlueprintGeneratedClass() = default;

FText UAssetDefinition_WidgetBlueprintGeneratedClass::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_WidgetBlueprintGeneratedClass", "Compiled Widget Blueprint");
}

FLinearColor UAssetDefinition_WidgetBlueprintGeneratedClass::GetAssetColor() const
{
	return FColor(121,149,207);
}

TSoftClassPtr<> UAssetDefinition_WidgetBlueprintGeneratedClass::GetAssetClass() const
{
	return UWidgetBlueprintGeneratedClass::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_WidgetBlueprintGeneratedClass::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::UI };
	return Categories;
}

#undef LOCTEXT_NAMESPACE
