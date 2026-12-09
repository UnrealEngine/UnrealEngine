// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_BaseEntity.h"

#include "Entity.h"
#include "EntityEditorStyle.h"

#define LOCTEXT_NAMESPACE "AssetDefinition_BaseEntity"

FText UAssetDefinition_BaseEntity::GetAssetDisplayName() const
{
	return LOCTEXT("AssetDefinition_BaseEntity", "Scene Graph Entity");
}

FLinearColor UAssetDefinition_BaseEntity::GetAssetColor() const
{
	return FLinearColor(FColor(134, 79, 208));
}

TSoftClassPtr<UObject> UAssetDefinition_BaseEntity::GetAssetClass() const
{
	return UBaseEntity::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_BaseEntity::GetAssetCategories() const
{
	return {};
}

const FSlateBrush* UAssetDefinition_BaseEntity::GetIconBrush(const FAssetData& InAssetData, const FName InClassName) const
{
	const FName IconName("ClassIcon." + UBaseEntity::StaticClass()->GetName());
	return FEntityEditorStyle::Get().GetBrush(IconName);
}

#undef LOCTEXT_NAMESPACE
