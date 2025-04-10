// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanPipelineSlotSelection.h"

FMetaHumanPaletteItemPath FMetaHumanPipelineSlotSelection::GetSelectedItemPath() const
{
	return FMetaHumanPaletteItemPath(ParentItemPath, SelectedItem);
}
