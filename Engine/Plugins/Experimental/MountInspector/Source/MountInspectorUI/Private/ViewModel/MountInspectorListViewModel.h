// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "ViewModel/MountInspectorViewModelTypes.h"

class FMountInspectorModel;
struct FMountInspectorSnapshot;

/**
 * What every tab shares: a list of rows filtered by name and state, with one selected row. Each tab derives from this, owns its
 * row type and decides how a selected row is identified across rebuilds. Game thread only.
 */
class FMountInspectorListViewModel
{
public:
	explicit FMountInspectorListViewModel(const FMountInspectorModel& InModel);
	virtual ~FMountInspectorListViewModel() = default;

	/** Rebuilds the rows from the model's current snapshot. The selection is kept by key, so it survives a refresh. */
	void Rebuild(bool bInFullPaths);

	void SetFilterText(FStringView Text);
	const FString& GetFilterText() const;

	void SetStateFilter(EMountInspectorStateFilter Filter);
	EMountInspectorStateFilter GetStateFilter() const;

	/** RowIndex is an index into the derived view's rows. INDEX_NONE clears the selection. */
	void SelectRow(int32 RowIndex);

	/** INDEX_NONE if nothing is selected. */
	int32 GetSelectedRow() const;

	/**
	 * True once after the selection was moved by keyboard or gamepad, or the view changed. The renderer calls this once per
	 * frame and scrolls the selected row into view when it returns true.
	 */
	bool ConsumeScrollSelectionIntoView();

	void RequestScrollSelectionIntoView();

protected:
	/** Handles the actions every list understands: moving the selection and cycling the state filter. Returns true if it acted. */
	bool HandleListAction(EMountInspectorAction Action);

	/** Refills the rows from GetSnapshot() and sets SelectedRow from the stored selection key. */
	virtual void RebuildRows() = 0;

	virtual int32 GetNumRows() const = 0;

	/** Stores a key for the row at SelectedRow, or clears it, so RebuildRows can find the row again. */
	virtual void UpdateSelectionKey() = 0;

	const FMountInspectorSnapshot& GetSnapshot() const;

	const FMountInspectorModel& Model;
	FString FilterText;
	EMountInspectorStateFilter StateFilter = EMountInspectorStateFilter::All;
	bool bFullPaths = false;
	int32 SelectedRow = INDEX_NONE;

private:
	/** Returns false if there are no rows to move over. */
	bool MoveSelection(int32 Delta);

	bool bScrollSelectionIntoView = false;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
