// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "UObject/WeakObjectPtrTemplates.h"

class UToolMenu;

namespace UE::Editor::Outliner::Helpers
{
	// Populates the folder-specific section of the LevelEditor TedsOutliner context menu.
	// Mirrors the layout of FActorBrowsingMode::FillDefaultContextBaseMenu.
	void FillFolderContextMenuSection(UToolMenu* InMenu, const TWeakObjectPtr<UWorld> World);
}
