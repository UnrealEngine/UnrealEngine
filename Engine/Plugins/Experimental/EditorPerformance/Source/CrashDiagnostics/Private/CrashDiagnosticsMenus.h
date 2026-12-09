// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"

class UToolMenu;

namespace UE::Editor::CrashDiagnostics
{
	/**
	 * The UToolMenus menus of the Crash Diagnostics panel. SEditorCrashesPanel generates the widgets for them.
	 */
	class FCrashDiagnosticsMenus
	{
	public:
		static const FName SettingsMenuName;
		static const FName RowContextMenuName;

		static void RegisterMenus();
		static void UnregisterMenus();

		/** Adds the "Analyze Crash" entry. Call this on every menu open, not once at registration */
		static void AddAIPromptEntries(UToolMenu& InMenu);

	private:
		static void RegisterSettingsMenu();
		static void RegisterRowContextMenu();
	};
}
