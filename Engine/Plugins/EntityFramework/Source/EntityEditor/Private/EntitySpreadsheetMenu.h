// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
