// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Insights/ObjectProfiler/IAssetInfoProvider.h"

#ifndef UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO
#if defined(__INTELLISENSE__)
#define UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO 1
#else
#define UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO !WITH_EDITOR
#endif
#endif

#if UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO

namespace UE::Insights::ObjectProfiler
{

class FAssetInfoProvider : public IAssetInfoProvider
{
private:
	class FAssetInfoCategory : public IAssetInfoCategory
	{
		friend class FAssetInfoProvider;

	public:
		FAssetInfoCategory() {}
		virtual ~FAssetInfoCategory() = default;

		virtual uint64 GetId() const override { return uint64(Name.GetComparisonIndex().ToUnstableInt()); }

		virtual FText GetDisplayName() const override { return DisplayName; }
		virtual FLinearColor GetColor() const override { return Color; }
		virtual const FSlateBrush* GetIcon() const override { return Icon; }

	private:
		FName Name;
		FName ParentCategoryName;
		FAssetInfoCategory* ParentCategory = nullptr;
		FText DisplayName;
		FLinearColor Color;
		const FSlateBrush* Icon = nullptr;
	};

public:
	FAssetInfoProvider();
	virtual ~FAssetInfoProvider();

	virtual const IAssetInfoCategory& GetClassCategory(const FName InClassName) const override;
	virtual const IAssetInfoCategory& GetObjectCategory(const FName InClassName, const TCHAR* InObjectName, const TCHAR* InObjectPath = nullptr) const override;

	virtual FText GetDisplayName(const FAssetData& InAssetData, const FName InClassName) const override;
	virtual FLinearColor GetColor(const FAssetData& InAssetData, const FName InClassName) const override;
	virtual const FSlateBrush* GetIcon(const FAssetData& InAssetData, const FName InClassName) const override;
	virtual const FSlateBrush* GetThumbnail(const FAssetData& InAssetData, const FName InClassName) const override;

private:
	void InitCategories();

private:
	TArray<FAssetInfoCategory> Categories;
	TMap<FName, uint32> Classes; // ClassName -> Category Index
	FAssetInfoCategory DefaultCategory;
};

} // namespace UE::Insights::ObjectProfiler

#endif // UE_INSIGHTS_WITH_CUSTOM_ASSET_INFO
