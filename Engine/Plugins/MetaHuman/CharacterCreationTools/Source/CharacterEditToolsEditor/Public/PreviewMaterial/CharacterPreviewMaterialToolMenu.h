// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Core
#include "HAL/Platform.h"

class UToolMenu;
class UCharacterPreviewMaterialTool;

/**
 * Populates a UToolMenu with the preview-material tool's appearance picker: one radio entry per
 * selectable appearance. Built from native FToolMenuSection / FToolMenuEntry so it inherits the
 * viewport toolbar menu styling; selecting an entry writes back to the tool.
 *
 * Reusable across character editors — a host adds a dynamic submenu (FToolMenuEntry::InitDynamicEntry)
 * whose builder resolves its UCharacterPreviewMaterialTool and calls FCharacterPreviewMaterialToolMenu::PopulateMenu.
 */
struct FCharacterPreviewMaterialToolMenu
{
	/** Adds the preview-material tool's sections/entries to InMenu. No-op if InTool is null. */
	static CHARACTEREDITTOOLSEDITOR_API void PopulateMenu(UToolMenu* InMenu, UCharacterPreviewMaterialTool* InTool);
};
