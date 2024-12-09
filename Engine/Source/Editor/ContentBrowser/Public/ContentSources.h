// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CollectionManagerTypes.h"

struct FContentSources
{
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnEnumerateCustomSourceItemDatas, TFunctionRef<bool(class FContentBrowserItemData&&)>)

	FOnEnumerateCustomSourceItemDatas OnEnumerateCustomSourceItemDatas;
	bool bIncludeVirtualPaths = true;

	FContentSources() = default;

	CONTENTBROWSER_API explicit FContentSources(FName InVirtualPath);
	CONTENTBROWSER_API explicit FContentSources(TArray<FName> InVirtualPaths);

	CONTENTBROWSER_API explicit FContentSources(FCollectionRef InCollection);
	CONTENTBROWSER_API explicit FContentSources(TArray<FCollectionRef> InCollections);

	CONTENTBROWSER_API FContentSources(TArray<FName> InVirtualPaths, TArray<FCollectionRef> InCollections);

	FContentSources(const FContentSources&) = default;
	FContentSources(FContentSources&&) = default;

	FContentSources& operator=(const FContentSources&) = default;
	FContentSources& operator=(FContentSources&&) = default;

	bool IsEmpty() const
	{
		return VirtualPaths.IsEmpty() && Collections.IsEmpty();
	}

	bool HasVirtualPaths() const
	{
		return !VirtualPaths.IsEmpty();
	}

	const TArray<FName>& GetVirtualPaths() const
	{
		return VirtualPaths;
	}

	CONTENTBROWSER_API void SetVirtualPath(FName InVirtualPath);
	CONTENTBROWSER_API void SetVirtualPaths(const TArray<FName>& InVirtualPaths);

	bool HasCollections() const
	{
		return !Collections.IsEmpty();
	}

	const TArray<FCollectionRef>& GetCollections() const
	{
		return Collections;
	}

	CONTENTBROWSER_API void SetCollection(const FCollectionRef& InCollection);
	CONTENTBROWSER_API void SetCollections(const TArray<FCollectionRef>& InCollections);

	bool IsIncludingVirtualPaths() const
	{
		return bIncludeVirtualPaths;
	}

	CONTENTBROWSER_API bool IsDynamicCollection() const;

	CONTENTBROWSER_API void Reset();

private:
	void SanitizeCollections();

	TArray<FName> VirtualPaths;
	TArray<FCollectionRef> Collections;
};
