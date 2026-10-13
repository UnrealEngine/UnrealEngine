// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "MountInspectorTypes.h"

class FMountInspectorModel;

/** What the user asked for, independent of the device and of the renderer that is drawing the panel. */
enum class EMountInspectorAction : uint8
{
	Up,
	Down,
	PageUp,
	PageDown,
	/** Changes the selected option in the options menu. */
	Activate,
	CycleStateFilter,
	/** Includes a disk scan. */
	Refresh,
	OpenOptions,
	/** Cancels a pending action, closes a menu, or closes the panel when nothing else is open. */
	Cancel,
};

enum class EMountInspectorStateFilter : uint8
{
	All = 0,
	/** At least one file is mounted. */
	Mounted,
	/** At least one file exists on disk and is not mounted. A container whose files are all missing is not included. */
	Unmounted,
	/** At least one file was reported by a provider but is not on disk. */
	Missing,
	/** At least one file is pending or failed to mount. */
	Problems,
	Num,
};

const TCHAR* LexToString(EMountInspectorStateFilter Filter);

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

/** One visible line. */
struct FMountInspectorRow
{
	/** Index into FMountInspectorSnapshot::Containers. */
	int32 DataIndex = INDEX_NONE;
};

/** Counts for the header line. NumShown counts only the rows that pass the filters. The other counts cover the whole snapshot. */
struct FMountInspectorSummary
{
	int32 NumContainers = 0;
	int32 NumShown = 0;
	int32 NumMounted = 0;
	int32 NumProblems = 0;
};

/**
 * All state and behavior of the panel. Renderers read it and forward input to it, and never keep state of their own.
 * Game thread only.
 */
class FMountInspectorViewModel
{
public:
	explicit FMountInspectorViewModel(FMountInspectorModel& InModel);

	/** Called when the panel opens. Does a full refresh. It only scans the disk if the ScanOnOpen option is on. */
	void Open();

	/** Re-gathers from the model every MountInspector.RefreshInterval seconds and rebuilds the rows when the snapshot changed. */
	void Tick(double CurrentTime);

	/** Returns true if the action did something. The input processor consumes a keyboard key only when this returns true, so other focused widgets get the rest. Gamepad keys are always consumed. */
	bool HandleAction(EMountInspectorAction Action);

	void SetFilterText(FStringView Text);
	void SetStateFilter(EMountInspectorStateFilter Filter);

	/** RowIndex is an index into GetRows(). INDEX_NONE clears the selection. */
	void SelectRow(int32 RowIndex);

	bool GetOptionValue(EMountInspectorOption Option) const;
	void SetOptionValue(EMountInspectorOption Option, bool bValue);

	/** Sets every option back to its default for this run. */
	void ResetOptions();

	bool IsOptionsOpen() const;

	int32 GetSelectedOptionRow() const;

	/** The directory text for a row in GetRows(), following the FullPaths option. */
	const FString& GetRowDirectory(int32 RowIndex) const;

	const FString& GetFilterText() const;
	EMountInspectorStateFilter GetStateFilter() const;

	TConstArrayView<FMountInspectorRow> GetRows() const;
	const FMountInspectorSummary& GetSummary() const;
	const FMountInspectorSnapshot& GetSnapshot() const;

	/** INDEX_NONE if nothing is selected. Selection is kept across snapshot rebuilds by container name and directory. */
	int32 GetSelectedRow() const;
	const FMountInspectorContainer* GetSelectedContainer() const;

	/**
	 * True once after the selection was moved by keyboard or gamepad. The renderer calls this once per frame and scrolls
	 * the selected row into view when it returns true.
	 */
	bool ConsumeScrollSelectionIntoView();

	/** Incremented every time the snapshot is rebuilt. */

	/** Fired when the user asks to close the panel. The host closes it, so this must not close it directly. */
	FSimpleDelegate OnCloseRequested;

private:
	void RefreshNow(bool bScanDisk);
	void RebuildRows();
	bool PassesFilters(const FMountInspectorContainer& Container) const;
	/** Returns false if there are no rows to move over. */
	bool MoveSelection(int32 Delta);
	void SyncRows();
	void SetSelectedRow(int32 RowIndex);
	bool HandleOptionsAction(EMountInspectorAction Action);

	FMountInspectorModel& Model;
	double LastRefreshTime = 0.0;
	uint32 LastSnapshotVersion = 0;

	FString FilterText;
	EMountInspectorStateFilter StateFilter = EMountInspectorStateFilter::All;

	TArray<FMountInspectorRow> Rows;
	/** Parallel to Rows. */
	TArray<FString> RowDirectories;
	FMountInspectorSummary Summary;
	bool bRowDirectoriesAreFull = false;

	bool bOptionsOpen = false;
	int32 SelectedOptionRow = 0;

	int32 SelectedRow = INDEX_NONE;
	FString SelectedName;
	FString SelectedDirectory;
	bool bScrollSelectionIntoView = false;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
