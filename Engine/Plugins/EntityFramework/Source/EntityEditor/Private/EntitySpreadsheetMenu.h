// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

namespace UE::EntityEditor
{
	/** Adds "Edit Selection in Spreadsheet" to the actor/outliner/prefab editor context menus. */
	class FEntitySpreadsheetMenu
	{
	public:
		void RegisterContextMenu();
		void UnregisterContextMenu();
	};
}
