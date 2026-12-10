// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Docking/TabManager.h"
#include "Templates/Function.h"

class SDockTab;
class SWindow;

namespace UE::Editor::DataStorage::FeatureOrchestrator
{

/**
 * The tab manager of one orchestrator pane.
 * 
 * FGlobalTabmanager only supports a single sub-manager per tab.\
 * The Feature Orchestrator is designed to allow for many different orchestrator instances within a single document tab.
 */
class FFeatureOrchestratorTabManager final : public FTabManager
{
public:
	/** @param InOwnerTab The document tab the tabs belong to, or nullptr for none. */
	static TSharedRef<FFeatureOrchestratorTabManager> Create(const TSharedPtr<SDockTab>& InOwnerTab);

	virtual ~FFeatureOrchestratorTabManager() override;

	TSharedPtr<SDockTab> GetOwnerTab() const { return OwnerTabPtr.Pin(); }

	/**
	 * Changes made within the lambda are not reported as user changes. May nest. A user change still waiting to be
	 * reported (FTabManager reports them after a delay) is reported first, rather than lost with the change's own.
	 */
	void MakeProgrammaticChange(TFunctionRef<void()> Change);

	/**
	 * Reports a user change now, if FTabManager is still waiting to report one: it waits seconds, so that resizing doesn't
	 * save on every step. Call every tick, so changes show at once.
	 */
	void ReportPendingUserChange();

	/** Whether the user changing the layout is reported: false during MakeProgrammaticChange. */
	bool IsUserChange() const { return ProgrammaticDepth == 0; }

	/** Broadcast after the user rearranges, opens or closes tabs. Not broadcast for changes made by MakeProgrammaticChange. */
	FSimpleMulticastDelegate& OnUserLayoutChanged() { return UserLayoutChanged; }

	/**
	 * Replace every area with the ones the layout describes, as a programmatic change. Floated areas are parented to the owner
	 * tab's window, and shown or hidden as RefreshFloatingWindows would.
	 *
	 * The caller must let go of the primary area widget from the previous rebuild first. A spawner won't spawn its tab again
	 * while the tab it spawned last is alive, and that area holds every one of them, so the rebuild would come up empty.
	 *
	 * @return The new primary area, or the null widget when the layout has none.
	 */
	TSharedRef<SWidget> Rebuild(const TSharedRef<FTabManager::FLayout>& Layout);

	/** Close every area, floated windows included, and unregister every spawner. For the owner of the manager going away. */
	void Shutdown();

	/** Makes this the manager whose floated windows are out, or not. Its document tab must be in front too for them to show. */
	void SetActive(bool bInActive);
	bool IsActive() const { return bActive; }

	/** Hides or shows the floated windows again, as they should be now. Call after restoring a layout, which makes them anew. */
	void RefreshFloatingWindows();

	/** The windows the tabs were floated into: every window a live tab is in, but the owner tab's. */
	TArray<TSharedRef<SWindow>> GetFloatingWindows() const;

	// FTabManager interface
public:	
	virtual void DrawAttention(const TSharedRef<SDockTab>& TabToHighlight) override;

protected:
	virtual void OnTabOpening(const TSharedRef<SDockTab>& TabBeingOpened) override;
	virtual void OnTabClosing(const TSharedRef<SDockTab>& TabBeingClosed) override;
	virtual void OnTabRelocated(const TSharedRef<SDockTab>& RelocatedTab, const TSharedPtr<SWindow>& NewOwnerWindow) override;
	// ~FTabManager interface

private:
	explicit FFeatureOrchestratorTabManager(const TSharedPtr<SDockTab>& InOwnerTab);

	bool ShouldShowFloatingWindows() const;
	void HandleTabForegrounded(TSharedPtr<SDockTab> NewForegroundTab, TSharedPtr<SDockTab> BackgroundedTab);

	/** Persisting is how FTabManager reports that the layout changed. */
	void HandlePersistLayout(const TSharedRef<FTabManager::FLayout>& Layout);

	/** Every tab this manager has spawned that is still open. */
	TArray<TWeakPtr<SDockTab>> LiveTabs;

	FSimpleMulticastDelegate UserLayoutChanged;

	FDelegateHandle TabForegroundedHandle;
	int32 ProgrammaticDepth = 0;
	bool bActive = true;
	bool bFloatingWindowsShown = true;
};

}
