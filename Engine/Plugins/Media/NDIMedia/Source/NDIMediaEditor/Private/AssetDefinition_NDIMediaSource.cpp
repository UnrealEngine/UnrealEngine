// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_NDIMediaSource.h"

#include "NDIMediaSource.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "AssetDefinition_NDIMediaSource"

FText UAssetDefinition_NDIMediaSource::GetAssetDisplayName() const
{
	return LOCTEXT("AssetDisplayName", "NDI Media Source");
}

FLinearColor UAssetDefinition_NDIMediaSource::GetAssetColor() const
{
	// From NDI Brand Guidelines:  #6257FF
	return FLinearColor(FColor(98, 87, 255));
}

TSoftClassPtr<UObject> UAssetDefinition_NDIMediaSource::GetAssetClass() const
{
	return UNDIMediaSource::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_NDIMediaSource::GetAssetCategories() const
{
	static const TArray<FAssetCategoryPath> Categories = {EAssetCategoryPaths::Media};
	return Categories;
}

#undef LOCTEXT_NAMESPACE
