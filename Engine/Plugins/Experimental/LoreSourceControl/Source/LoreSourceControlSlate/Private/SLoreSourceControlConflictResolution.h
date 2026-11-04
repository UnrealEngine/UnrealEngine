// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWidget.h"

class ILoreSourceControlConflictResolutionController;

/** 
 * @param Controller	An input/output interface for the widget.
 * @return a new LoreSlate Conflict Resolution widget
 */
TSharedRef<SWidget> MakeLoreSourceControlConflictResolution(const TSharedPtr<ILoreSourceControlConflictResolutionController>& Controller);