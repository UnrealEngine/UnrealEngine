// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPinnedSlotSelection.h"

bool FMetaHumanPinnedSlotSelection::IsItemPinned(TConstArrayView<FMetaHumanPinnedSlotSelection> SortedSelections, const FMetaHumanPaletteItemPath& ItemPath)
{
	return SortedSelections.ContainsByPredicate([&ItemPath](const FMetaHumanPinnedSlotSelection& SortedSelection)
		{
			return SortedSelection.Selection.GetSelectedItemPath() == ItemPath;
		});
}
