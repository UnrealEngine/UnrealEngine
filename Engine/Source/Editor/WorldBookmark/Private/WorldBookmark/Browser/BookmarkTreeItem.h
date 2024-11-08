// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "WorldBookmark/Browser/TreeItem.h"

#include "AssetRegistry/AssetData.h"

struct FWorldBookmarkTreeItem : public ITreeItem
{
public:
	FWorldBookmarkTreeItem(const FAssetData& InBookmarkAsset)
		: ITreeItem(Type)
		, BookmarkAsset(InBookmarkAsset)
	{
	}

	/** Static type identifier for this tree item class */
	static const ETreeItemType Type;

	FAssetData BookmarkAsset;

	virtual FString GetName() const override
	{
		return BookmarkAsset.AssetName.ToString();
	}

	const FSoftObjectPath& GetBookmarkWorld() const;

private:

	mutable FSoftObjectPath CachedBookmarkWorld;
};

typedef TSharedPtr<FWorldBookmarkTreeItem> FWorldBookmarkTreeItemPtr;
typedef TSharedRef<FWorldBookmarkTreeItem> FWorldBookmarkTreeItemRef;
