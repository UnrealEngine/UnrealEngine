// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"

class SWidget;
struct FPointerEvent;

namespace UE::AssetProvenanceUI
{
/** One entry of a copy menu. */
struct FCopyMenuEntry
{
	FText Label;
	FText Tooltip;

	/** What choosing the entry places on the clipboard. */
	FString Text;
};

/** Opens a context menu at the cursor of InMouseEvent, with one entry per element of InEntries. Does nothing when InEntries is empty. */
void OpenCopyMenu(const TSharedRef<SWidget>& InParent, const FPointerEvent& InMouseEvent, TConstArrayView<FCopyMenuEntry> InEntries);
}
