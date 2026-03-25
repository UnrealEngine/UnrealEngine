// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Color.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"

struct FAssetData;
struct FSlateBrush;

namespace UE::Insights
{
	class FTableTreeNode;
}

namespace UE::Insights::ObjectProfiler
{

class FObjectNode;
struct FAssetInfoNode;

class IAssetInfoCategory
{
public:
	IAssetInfoCategory() = default;
	virtual ~IAssetInfoCategory() = default;

	virtual uint64 GetId() const = 0;

	virtual FText GetDisplayName() const = 0;
	virtual FLinearColor GetColor() const = 0;
	virtual const FSlateBrush* GetIcon() const = 0;
};

class IAssetInfoProvider
{
public:
	IAssetInfoProvider() = default;
	virtual ~IAssetInfoProvider() = default;

	virtual const IAssetInfoCategory& GetClassCategory(const FName InClassName) const = 0;
	virtual const IAssetInfoCategory& GetObjectCategory(const FName InClassName, const TCHAR* InObjectName, const TCHAR* InObjectPath = nullptr) const = 0;

	virtual FText GetDisplayName(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual FLinearColor GetColor(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual const FSlateBrush* GetIcon(const FAssetData& InAssetData, const FName InClassName) const = 0;
	virtual const FSlateBrush* GetThumbnail(const FAssetData& InAssetData, const FName InClassName) const = 0;

	virtual bool GetAssetData(const FObjectNode& InObjectNode, FAssetData& OutAsset) const { return false; }
	virtual bool FindMatchedAsset(const TArray<TSharedPtr<FTableTreeNode>>& InSelectedNodes, FAssetData& OutAsset) const { return false; }

	virtual bool GetActors(const FAssetData& InAssetData, TArray<FSoftObjectPath>& OutActors) const { return false; }

	virtual bool BrowseToAsset(const FAssetInfoNode& InAssetInfo) const { return false; }
	virtual bool BrowseToActor(const FAssetInfoNode& InAssetInfo) const { return false; }
};

} // namespace UE::Insights::ObjectProfiler
