// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Script/AssetDefinition_Blueprint.h"
#include "VirtualSubjects/LiveLinkBlueprintVirtualSubject.h"
#include "AssetDefinition_LiveLinkBlueprintVirtualSubject.generated.h"

UCLASS()
class UAssetDefinition_LiveLinkBlueprintVirtualSubject : public UAssetDefinition_Blueprint
{
	GENERATED_BODY()
public:
	// UAssetDefinition Begin
	virtual FText GetAssetDisplayName() const override { return NSLOCTEXT("AssetDefinition", "AssetDefinition_LiveLinkBlueprintVirtualSubject", "Blueprint Virtual Subject"); }
	virtual TSoftClassPtr<UObject> GetAssetClass() const override { return ULiveLinkBlueprintVirtualSubject::StaticClass(); }
	virtual TConstArrayView<FAssetCategoryPath> GetAssetCategories() const override
	{
		static const TArray<FAssetCategoryPath> Categories = 
			{
				FAssetCategoryPath(EAssetCategoryPaths::Misc, NSLOCTEXT("AssetDefinition", "AssetDefinition_LiveLinkBlueprintVirtualSubjectSubMenu", "Other"), ECategoryMenuType::Section)
			};
		return Categories;
	}
	// UAssetDefinition End
};
