// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_BaseComponent.h"

#include "Component.h"
#include "EntityEditorStyle.h"

#define LOCTEXT_NAMESPACE "AssetDefinition_BaseComponent"

FText UAssetDefinition_BaseComponent::GetAssetDisplayName() const
{
	return LOCTEXT("AssetDefinition_BaseComponent", "Scene Graph Component");
}

FLinearColor UAssetDefinition_BaseComponent::GetAssetColor() const
{
	return FLinearColor(FColor(164, 109, 238));
}

TSoftClassPtr<UObject> UAssetDefinition_BaseComponent::GetAssetClass() const
{
	return UBaseComponent::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_BaseComponent::GetAssetCategories() const
{
	return {};
}

const FSlateBrush* UAssetDefinition_BaseComponent::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	const FName IconName("ClassIcon." + UBaseComponent::StaticClass()->GetName());
	return FEntityEditorStyle::Get().GetBrush(IconName);
}

#undef LOCTEXT_NAMESPACE
