// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPaletteItemPath.h"

#include "Algo/NoneOf.h"

const FMetaHumanPaletteItemPath FMetaHumanPaletteItemPath::Collection;

FMetaHumanPaletteItemPath::FMetaHumanPaletteItemPath(const FMetaHumanPaletteItemKey& InItem)
	: Item(InItem)
{
}

FMetaHumanPaletteItemPath::FMetaHumanPaletteItemPath(const TArray<FMetaHumanPaletteItemKey>& InParentItems, const FMetaHumanPaletteItemKey& InItem)
	: ParentItems(InParentItems)
	, Item(InItem)
{
	check(Algo::NoneOf(InParentItems, &FMetaHumanPaletteItemKey::IsNull));
}

FMetaHumanPaletteItemPath::FMetaHumanPaletteItemPath(const FMetaHumanPaletteItemPath& InParentItemPath, const FMetaHumanPaletteItemKey& InItem)
	: Item(InItem)
{
	// Populate ParentItems only if it would be meaningful
	if (!InParentItemPath.IsEmpty()
		&& !InItem.IsNull())
	{
		ParentItems.Append(InParentItemPath.ParentItems);
		ParentItems.Add(InParentItemPath.Item);
	}
}

bool FMetaHumanPaletteItemPath::IsEmpty() const
{
	// If the path is non-empty, the last item in the path (stored in Item) must be valid.
	return Item.IsNull();
}

int32 FMetaHumanPaletteItemPath::GetNumPathEntries() const
{
	if (Item.IsNull())
	{
		return 0;
	}

	return ParentItems.Num() + 1;
}

FMetaHumanPaletteItemKey FMetaHumanPaletteItemPath::GetPathEntry(int32 Index) const
{
	check(!Item.IsNull());
	check(Index >= 0);
	check(Index < GetNumPathEntries());

	if (Index == ParentItems.Num())
	{
		return Item;
	}
	
	return ParentItems[Index];
}

bool FMetaHumanPaletteItemPath::IsDirectChildPathOf(const FMetaHumanPaletteItemPath& ParentPath) const
{
	if (GetNumPathEntries() != ParentPath.GetNumPathEntries() + 1)
	{
		return false;
	}

	if (ParentPath.IsEmpty())
	{
		// This must be a path with no parent items, so there are no entries to compare.
		return true;
	}

	for (int32 Index = 0; Index < ParentPath.ParentItems.Num(); Index++)
	{
		if (ParentPath.ParentItems[Index] != ParentItems[Index])
		{
			return false;
		}
	}

	return ParentItems.Last() == ParentPath.Item;
}

void FMetaHumanPaletteItemPath::Append(const FMetaHumanPaletteItemPath& PathToAppend)
{
	if (PathToAppend.IsEmpty())
	{
		return;
	}

	if (IsEmpty())
	{
		*this = PathToAppend;
		return;
	}

	ParentItems.Add(Item);
	ParentItems.Append(PathToAppend.ParentItems);

	Item = PathToAppend.Item;
}

FString FMetaHumanPaletteItemPath::ToDebugString() const
{
	if (IsEmpty())
	{
		return TEXT("(empty path)");
	}

	if (ParentItems.Num() == 0)
	{
		return Item.ToDebugString();
	}

	const FString ParentPath = FString::JoinBy(ParentItems, TEXT("."), &FMetaHumanPaletteItemKey::ToDebugString);
	
	return ParentPath + TEXT(".") + Item.ToDebugString();
}
