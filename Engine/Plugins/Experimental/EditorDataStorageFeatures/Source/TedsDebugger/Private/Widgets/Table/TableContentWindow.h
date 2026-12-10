// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"

class FSpawnTabArgs;
class FTabManager;
class SDockTab;
class SWidget;
class SWindow;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::Debug
{
	/**
	 * The window a table's rows are shown in, shared by every card so each table gets a tab beside the others instead of a
	 * window of its own. The tabs are dock tabs with dragging turned off. Which tables are open outlives the window, so
	 * reopening it brings back what was there.
	 */
	class FTableContentWindow : public TSharedFromThis<FTableContentWindow>
	{
	public:
		explicit FTableContentWindow(ICoreProvider& InStorage);
		~FTableContentWindow();

		/** Opens the window if it is not up, gives the table a tab if it has not got one, and brings that tab to the front. */
		void ShowTable(TableHandle Table);

	private:
		void EnsureWindow();
		void OnWindowClosed(const TSharedRef<SWindow>& ClosedWindow);

		/** Never shown. Table tabs are inserted next to it, which keeps them in this window's stack. */
		TSharedRef<SDockTab> SpawnAnchorTab(const FSpawnTabArgs& Arguments);

		TSharedRef<SDockTab> CreateTableTab(TableHandle Table);
		void OnTableTabClosed(TSharedRef<SDockTab> ClosedTab, TableHandle Table);

		/** A table viewer over the table's rows, built when the table is given a tab and again when the window reopens. */
		TSharedRef<SWidget> CreateContentView(TableHandle Table) const;

		const FVector2f WindowSize = FVector2f(900.0f, 500.0f);

		ICoreProvider* Storage = nullptr;
		TSharedPtr<SWindow> Window;
		TSharedPtr<FTabManager> TabManager;
		TSharedPtr<SDockTab> HostTab;
		/** Every table given a tab, in the order they were opened, so the window can be rebuilt with the same set. */
		TArray<TableHandle> OpenTables;
		/** The tab showing each open table, so asking for one already up focuses it instead of adding a second. */
		TMap<TableHandle, TWeakPtr<SDockTab>> OpenTabs;
	};
} // namespace UE::Editor::DataStorage::Debug
