// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_DNA3Asset.h"

#include "DNA3Asset.h"

#include "AssetDefinition.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_DNA3Asset)

#define LOCTEXT_NAMESPACE "AssetDefinition_DNA3Asset"

FText UAssetDefinition_DNA3Asset::GetAssetDisplayName() const
{
	return LOCTEXT("DNA3AssetDisplayName", "DNA3");
}

FLinearColor UAssetDefinition_DNA3Asset::GetAssetColor() const
{
	return FLinearColor(FColor(64, 192, 160));
}

TSoftClassPtr<UObject> UAssetDefinition_DNA3Asset::GetAssetClass() const
{
	return UDNA3Asset::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_DNA3Asset::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = {EAssetCategoryPaths::Animation};
	return Categories;
}

#undef LOCTEXT_NAMESPACE
