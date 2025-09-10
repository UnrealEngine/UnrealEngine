// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

class FControlRigEditMode;
class FSpawnTabArgs;
class FTabManager;
class FToolBarBuilder;
class FWorkspaceItem;
class SDockTab;

namespace UE::ControlRigEditor
{
class FRigSelectionViewModel;
	
/**
 * Manages UI that is used for constraining, namely:
 * - SControlRigSnapper
 * - SRigSpacePickerWidget
 * - SConstraintsEditionWidget
 *
 * This class responsibility is spawning & managing a window with tab-like buttons to switch between these widgets. 
 */
class FConstrainToolsManager : public FNoncopyable
{
public:

	explicit FConstrainToolsManager(
		const TSharedRef<FTabManager>& InToolkitTabManager,
		const TSharedRef<FWorkspaceItem>& InWorkspaceMenuGroup,
		FControlRigEditMode& InOwningEditMode UE_LIFETIMEBOUND,
		const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel
		);
	~FConstrainToolsManager();
	
	void ToggleVisibility() const;
	void ShowWidget() const;
	void HideWidget() const;
	bool IsShowingWidget() const;

private:

	/** Used to show / hide the tab containing our widgets. */
	const TSharedRef<FTabManager> TabManager;

	/** Needed to construct widget hierarchy.  */
	FControlRigEditMode& OwningEditMode;
	/** Handles selection changing. Needed to construct widget hierarchy. */
	const TSharedRef<FRigSelectionViewModel> SelectionViewModel;

	/** The tab we spawned. Used to detect whether the tab is currently being shown. */
	TWeakPtr<SDockTab> SpawnedTab;

	// Tab spawning
	void RegisterTabSpawner(const TSharedRef<FTabManager>& InTabManager, const TSharedRef<FWorkspaceItem>& InWorkspaceMenuGroup);
	void UnregisterTabSpawner(const TSharedRef<FTabManager>& InTabManager);
	TSharedRef<SDockTab> SpawnSnapperTab(const FSpawnTabArgs& Args);
};
}

