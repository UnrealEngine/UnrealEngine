// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPaletteItemPath.h"

bool FMetaHumanPaletteItemPath::IsEmpty() const
{
	// If the path is non-empty, the last item in the path (stored in Item) must be valid.
	return Item.IsNull();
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
