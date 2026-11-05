// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class ILoreSourceControlBranchExplorerController;

/**
 * @param Controller	An input/output interface for the widget.
 * @return a new LoreSlate Branch Explorer widget
 */
TSharedRef<SWidget> MakeLoreSourceControlBranchExplorer(const TSharedPtr<ILoreSourceControlBranchExplorerController>& Controller, bool bIsDrawer = false);
