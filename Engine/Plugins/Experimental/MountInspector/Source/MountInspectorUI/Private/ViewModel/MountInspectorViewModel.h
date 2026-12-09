// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "ViewModel/MountInspectorBundlesViewModel.h"
#include "ViewModel/MountInspectorContainersViewModel.h"
#include "ViewModel/MountInspectorViewModelTypes.h"

class FMountInspectorModel;
struct FMountInspectorSnapshot;

enum class EMountInspectorTab : uint8
{
	Containers = 0,
	/** Only available when the snapshot has a bundle manager. */
	Bundles,
	Num,
};

const TCHAR* LexToString(EMountInspectorTab Tab);

/** Toggles in the options menu. Each one is backed by a console variable of the same name under MountInspector. */
enum class EMountInspectorOption : uint8
{
	/** Re-gather every MountInspector.RefreshInterval seconds while the panel is open. */
	LiveRefresh = 0,
	/** Scan the pak folders for files on disk when the panel opens. */
	ScanOnOpen,
	/** Show full directory paths instead of paths relative to the root directory. */
	FullPaths,
	Num,
};

const TCHAR* LexToString(EMountInspectorOption Option);

/**
 * The panel: which tab is active, the options menu, refreshing the model, and routing input to the active tab. Each tab has
 * its own view model with its own rows, filters and selection. Renderers read these and forward input to them, and never keep
 * state of their own. Game thread only.
 */
class FMountInspectorViewModel
{
public:
	explicit FMountInspectorViewModel(FMountInspectorModel& InModel);

	/** Called when the panel opens. Does a full refresh. It only scans the disk if the ScanOnOpen option is on. */
	void Open();

	/** Re-gathers from the model every MountInspector.RefreshInterval seconds and rebuilds the tabs when the snapshot changed. */
	void Tick(double CurrentTime);

	/**
	 * Returns true if the action did something. The input processor consumes a keyboard key only when this returns true, so
	 * other focused widgets get the rest. Gamepad keys are always consumed.
	 */
	bool HandleAction(EMountInspectorAction Action);

	/** Does nothing if the tab isn't available. */
	void SetActiveTab(EMountInspectorTab Tab);
	EMountInspectorTab GetActiveTab() const;
	bool IsTabAvailable(EMountInspectorTab Tab) const;

	FMountInspectorContainersViewModel& GetContainersView();
	FMountInspectorBundlesViewModel& GetBundlesView();

	/** The active tab, for the controls every tab shares: the name filter, the state filter and the selection. */
	FMountInspectorListViewModel& GetActiveView();

	/**
	 * On the Install Bundles tab, switches to the Containers tab showing the selected container, or the containers of the unbundled
	 * group. Returns false for a bundle row, whose containers are already listed under it, and when nothing is selected.
	 */
	bool ShowSelectionInContainers();

	bool GetOptionValue(EMountInspectorOption Option) const;
	void SetOptionValue(EMountInspectorOption Option, bool bValue);

	/** Sets every option back to its default for this run. */
	void ResetOptions();

	bool IsOptionsOpen() const;
	int32 GetSelectedOptionRow() const;

	const FMountInspectorSnapshot& GetSnapshot() const;

	/** Fired when the user asks to close the panel. The host closes it, so this must not close it directly. */
	FSimpleDelegate OnCloseRequested;

private:
	void RefreshNow(bool bScanDisk);
	void RebuildViews();
	/** Rebuilds the tabs if something else refreshed the shared model since the last rebuild, which leaves their rows pointing into the old snapshot. */
	void SyncViews();
	bool CycleTab(int32 Delta);
	bool HandleOptionsAction(EMountInspectorAction Action);

	FMountInspectorModel& Model;
	double LastRefreshTime = 0.0;
	uint32 LastSnapshotVersion = 0;
	bool bViewsUseFullPaths = false;

	EMountInspectorTab ActiveTab = EMountInspectorTab::Containers;
	FMountInspectorContainersViewModel ContainersView;
	FMountInspectorBundlesViewModel BundlesView;

	bool bOptionsOpen = false;
	int32 SelectedOptionRow = 0;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
