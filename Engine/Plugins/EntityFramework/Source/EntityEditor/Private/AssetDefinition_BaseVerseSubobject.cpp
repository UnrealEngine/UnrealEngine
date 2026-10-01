// Copyright Epic Games, Inc. All Rights Reserved.

#include "AssetDefinition_BaseVerseSubobject.h"

#include "VerseVM/VVMVerseSubobjectBase.h"

#define LOCTEXT_NAMESPACE "AssetDefinition_BaseVerseSubobject"

FText UAssetDefinition_BaseVerseSubobject::GetAssetDisplayName() const
{
	return LOCTEXT("AssetDefinition_BaseVerseSubobject", "Scene Graph");
}

FLinearColor UAssetDefinition_BaseVerseSubobject::GetAssetColor() const
{
	return FLinearColor(FColor(104, 49, 178));
}

TSoftClassPtr<UObject> UAssetDefinition_BaseVerseSubobject::GetAssetClass() const
{
	return UBaseVerseSubobject::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_BaseVerseSubobject::GetAssetCategories() const
{
	return {};
}

#undef LOCTEXT_NAMESPACE
