// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPaletteItemPath.h"

bool FMetaHumanPaletteItemPath::IsEmpty() const
{
	// If the path is non-empty, the last item in the path (stored in Item) must be valid.
	return Item.IsNull();
}
