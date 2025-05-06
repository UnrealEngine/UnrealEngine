// Copyright Epic Games, Inc. All Rights Reserved.

#include "StructUtilsMetadata.h"

#include "StructUtils/PropertyBag.h"

namespace UE::StructUtils::Metadata
{
	// For properties
	const FName EnableCategoriesName = TEXT("EnableCategories");
	const FName CategoryName = TEXT("Category");

	// For the bag
	const FName HideInDetailPanelsName = TEXT("HideInDetailPanel");
	const FName ShowOnlyInnerPropertiesName = TEXT("ShowOnlyInnerProperties");
	const FName FixedLayoutName = TEXT("FixedLayout");
	const FName DefaultTypeName = TEXT("DefaultType");
	const FName AllowContainersName = TEXT("AllowContainers");
	UE_DEPRECATED(5.6, "Use 'AllowContainers' instead.");
	const FName AllowArraysName = TEXT("AllowArrays");
	const FName IsPinTypeAcceptedName = TEXT("IsPinTypeAccepted");
	const FName CanRemovePropertyName = TEXT("CanRemoveProperty");
	const FName ChildRowFeaturesName = TEXT("ChildRowFeatures");

	bool AreCategoriesEnabled(const FPropertyBagPropertyDesc& OutDesc)
	{
		return OutDesc.MetaData.ContainsByPredicate([](const FPropertyBagPropertyDescMetaData& MetaData) { return MetaData.Key == EnableCategoriesName; });
	}

	void EnableCategories(FPropertyBagPropertyDesc& OutDesc)
	{
		if (!AreCategoriesEnabled(OutDesc))
		{
			OutDesc.MetaData.Emplace(FPropertyBagPropertyDescMetaData(EnableCategoriesName, {}));
		}
	}

	void DisableCategories(FPropertyBagPropertyDesc& OutDesc)
	{
		OutDesc.MetaData.RemoveAllSwap([](const FPropertyBagPropertyDescMetaData& MetaData)
		{
			return MetaData.Key == EnableCategoriesName;
		});
	}

	void SetCategory(FPropertyBagPropertyDesc& OutDesc, const FString& InGroupLabel, const bool bAutoEnableCategories)
	{
		if (FPropertyBagPropertyDescMetaData* MetaData = OutDesc.MetaData.FindByPredicate([](const FPropertyBagPropertyDescMetaData& InMetaData) { return InMetaData.Key == CategoryName; }))
		{
			MetaData->Value = InGroupLabel;
		}
		else
		{
			OutDesc.MetaData.Emplace(FPropertyBagPropertyDescMetaData(CategoryName, InGroupLabel));
		}

		if (bAutoEnableCategories)
		{
			EnableCategories(OutDesc);
		}
	}

	void RemoveCategory(FPropertyBagPropertyDesc& OutDesc, const bool bAutoDisableCategories)
	{
		OutDesc.MetaData.RemoveAllSwap([](const FPropertyBagPropertyDescMetaData& MetaData)
		{
			return MetaData.Key == CategoryName;
		});

		if (bAutoDisableCategories)
		{
			DisableCategories(OutDesc);
		}
	}

	FString GetCategory(const FPropertyBagPropertyDesc& InDesc)
	{
		if (const FPropertyBagPropertyDescMetaData* MetaData = InDesc.MetaData.FindByPredicate([](const FPropertyBagPropertyDescMetaData& InMetaData) { return InMetaData.Key == CategoryName; }))
		{
			return MetaData->Value;
		}

		return FString("");
	}
}
