// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Delegates/Delegate.h"
#include "Templates/SharedPointer.h"

enum ETreeItemType
{
	Folder,
	WorldBookmark
};

// Define a common base class for your items
struct ITreeItem : public TSharedFromThis<ITreeItem>
{
public:
	virtual FString GetName() const = 0;

	/** Attempt to cast this item to another type if it is of that type. Returns nullptr if it fails */
	template <typename T>
	T* Cast()
	{
		return TreeItemType == T::Type ? StaticCast<T*>(this) : nullptr;
	}

	/** Attempt to cast this item to another type if it is of that type. Returns nullptr if it fails */
	template <typename T>
	const T* Cast() const
	{
		return TreeItemType == T::Type ? StaticCast<const T*>(this) : nullptr;
	}

	/** Returns true if this item is of the specified type */
	template <typename T>
	bool IsA() const
	{
		return TreeItemType == T::Type;
	}
	
	bool bInEditingMode = false;

	/** Delegate for when the context menu requests a rename */
	DECLARE_DELEGATE(FOnRenameRequested);
	FOnRenameRequested OnRenameRequested;

	/** Tree item type identifier */
	ETreeItemType TreeItemType;

protected:
	/** Default constructor */
	ITreeItem(ETreeItemType InType) : TreeItemType(InType) {}
	virtual ~ITreeItem()
	{
	}
};

typedef TSharedPtr<ITreeItem> FTreeItemPtr;
typedef TSharedRef<ITreeItem> FTreeItemRef;
