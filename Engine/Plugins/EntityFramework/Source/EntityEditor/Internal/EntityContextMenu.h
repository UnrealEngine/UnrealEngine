// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "DataStorage/Handles.h"

class UToolMenu;
struct FToolMenuSection;

class FEntityContextMenu
{
public:
	void RegisterContextMenu();
	void UnregisterContextMenu();

	ENTITYEDITOR_API static void FillEntityContextMenu(FToolMenuSection& InSection, TNotNull<verse::entity*> InEntity);
	ENTITYEDITOR_API static void FillComponentContextMenu(FToolMenuSection& InSection, TNotNull<verse::component*> InComponent);

	/** Returns true if the 'Log Overrides' context menu entry should be shown (controlled by EntityEditor.ShowLogOverridesCommand). */
	ENTITYEDITOR_API static bool IsLogOverridesEnabled();

private:
	void FillMenu(UToolMenu* InMenu);
	bool GetSelectionData(UToolMenu* InMenu, TArray<TNotNull<verse::entity*>>& OutSelectedEntities, bool& bOutOnlySelectedEntities);
};
