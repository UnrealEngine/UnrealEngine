// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyTableTypeHandler.h"
#include "HierarchyTable.h"
#include "Styling/SlateColor.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

FSlateIcon UHierarchyTable_TableTypeHandler::GetEntryIcon(const int32 EntryIndex) const
{
	return FSlateIcon();
}

FSlateColor UHierarchyTable_TableTypeHandler::GetEntryIconColor(const int32 EntryIndex) const
{
	return FSlateColor::UseForeground();
}