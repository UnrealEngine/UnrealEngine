// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Docking/TabManager.h"
#include "TedsFeatureOrchestratorTabs.h"
#include "FeatureOrchestratorTabManager.h"

class SBox;
class SDockTab;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/**
 * The tab layout of an orchestrator pane: a tab manager of its own, which the tabs registered by features are spawned into.
 *
 * A host that places the pane in a document tab of its own hands that tab over, so the tabs belong to its window. Otherwise
 * the pane can be hosted by any widget, and the tab manager has no owner tab. See FFeatureOrchestratorTabManager.
 *
 * Placements are applied as layout extensions, which only take effect when a layout is restored. The layout keeps the
 * location of every tab it has placed, open or closed, so reopening one needs nothing more. Opening a tab that has never
 * been placed rebuilds the layout from its current state with the new tab added. Open tabs keep their content through a
 * rebuild, so it doesn't lose what the user was doing.
 *
 * Features reach it through the tab functions of IFeatureContext, which the pane forwards here.
 */
class FFeatureOrchestratorTabLayout final : public TSharedFromThis<FFeatureOrchestratorTabLayout>
{
public:
	/** @param InOwnerTab The document tab the layout's tabs belong to, or nullptr for none. */
	explicit FFeatureOrchestratorTabLayout(const TSharedPtr<SDockTab>& InOwnerTab = nullptr);
	~FFeatureOrchestratorTabLayout();

	/** The widget hosting the layout. Its content is replaced whenever the layout is rebuilt. */
	TSharedRef<SWidget> GetWidget() const;

	TSharedRef<FFeatureOrchestratorTabManager> GetTabManager() const { return TabManager.ToSharedRef(); }

	/** Calls the function with the ID of each tab currently registered by the available features. */
	void ForEachRegisteredTabId(TFunctionRef<void(FName TabId)> Function) const;

	/**
	 * Replace the arrangement of the tabs with the given layout. Tabs it names that aren't registered are left closed where it
	 * puts them, and registered tabs it doesn't name are placed by their FTabPlacement. Open tabs keep their content.
	 */
	void RestoreLayout(const TSharedRef<FTabManager::FLayout>& Layout);

	/** The current arrangement of the tabs, including the region placeholders and the closed tabs that have a place. */
	TSharedRef<FTabManager::FLayout> PersistLayout() const;

	/** Broadcast after the user rearranges, opens or closes tabs. Not broadcast for RestoreLayout, or for features opening tabs. */
	FSimpleMulticastDelegate& OnLayoutChanged() { return TabManager->OnUserLayoutChanged(); }

	/** Broadcast after a tab is registered or unregistered. */
	FSimpleMulticastDelegate& OnRegisteredTabsChanged() { return RegisteredTabsChanged; }

	/** Restore the layout if it hasn't been yet, then apply the open requests made since the last flush. */
	void Flush();

	/** @see IFeatureContext::RegisterTab */
	void RegisterTab(FTabRegistration Registration);

	/** @see IFeatureContext::UnregisterTab */
	void UnregisterTab(FName TabId);

	/** @see IFeatureContext::OpenTab */
	void OpenTab(FName TabId);

	/** @see IFeatureContext::CloseTab */
	void CloseTab(FName TabId);

	/** @see IFeatureContext::IsTabOpen */
	bool IsTabOpen(FName TabId) const;

private:
	struct FRegisteredTab
	{
		FTabRegistration Registration;

		/**
		 * Created when a tab is spawned without it, and kept for as long as a tab shows it. A rebuild hands it from the tab
		 * it replaces to the replacement. It is dropped when the tab closes, whether the user, a feature or a rebuild that
		 * doesn't open the tab again closed it.
		 */
		TSharedPtr<SWidget> Content;

		/**
		 * The tab currently showing the content, only to tell its closing apart from the late closing of the tabs a rebuild
		 * replaced, which are ignored. To find the open tab, ask the tab manager.
		 */
		TWeakPtr<SDockTab> LiveTab;
	};

	/** The regions every layout starts from. Each holds a closed placeholder tab, so it keeps its place while empty. */
	static TSharedRef<FTabManager::FLayout> MakeBaseLayout();

	/** Place every registered tab the layout doesn't know yet. Those waiting to open are placed open. */
	void PlaceNewTabs(const TSharedRef<FTabManager::FLayout>& Layout);

	void Restore(const TSharedRef<FTabManager::FLayout>& Layout);

	TSharedRef<SDockTab> SpawnTab(const FSpawnTabArgs& Args, FName TabId);
	void OnTabClosed(TSharedRef<SDockTab> Tab, FName TabId);

	FSimpleMulticastDelegate RegisteredTabsChanged;

	TSharedPtr<FFeatureOrchestratorTabManager> TabManager;

	/** The Window menu section the registered tabs are listed under. */
	TSharedPtr<FWorkspaceItem> MenuGroup;

	TSharedPtr<SBox> Host;

	TMap<FName, FRegisteredTab> Tabs;

	/** Every tab the layout has a location for, including the region placeholders. */
	TSet<FName> PlacedTabs;

	/** Tabs asked to open that will be opened by the next flush. */
	TSet<FName> PendingOpens;

	bool bHasRestored = false;
};

}
