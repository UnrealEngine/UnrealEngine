// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

#define UE_API CHARACTEREDITTOOLSEDITOR_API

class UToolMenu;
class UCharacterMaterialEditTool;

/**
 * Populates a UToolMenu with the material-edit tool's appearance picker: one radio entry per
 * selectable appearance. Built from native FToolMenuSection / FToolMenuEntry so it inherits the
 * viewport toolbar menu styling; selecting an entry writes back to the tool.
 *
 * Reusable across character editors — a host adds a dynamic submenu (FToolMenuEntry::InitDynamicEntry)
 * whose builder resolves its UCharacterMaterialEditTool and calls FCharacterPreviewMaterialToolMenu::PopulateMenu.
 */
struct FCharacterPreviewMaterialToolMenu
{
	/** Adds the tool's appearance sections/entries to InMenu. No-op if InTool is null. */
	static UE_API void PopulateMenu(UToolMenu* InMenu, UCharacterMaterialEditTool* InTool);
};

#undef UE_API
