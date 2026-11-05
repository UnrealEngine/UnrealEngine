// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class ILoreSourceControlBranchHistoryController;

/** 
 * @param Controller	An input/output interface for the widget.
 * @return a new LoreSlate Branch History widget
 */
TSharedRef<SWidget> MakeLoreSourceControlBranchHistory(const TSharedPtr<ILoreSourceControlBranchHistoryController>& Controller);