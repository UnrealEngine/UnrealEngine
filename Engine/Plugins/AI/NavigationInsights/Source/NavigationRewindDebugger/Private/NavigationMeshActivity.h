// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "NavigationWorldSelection.h"
#include "RewindDebuggerTypes.h"

class FNavigationEventReadModel;

namespace RewindDebugger
{
	class FRewindDebuggerTrack;
}

/** Recorded activity of one navmesh, counted when events arrive so reading it never scans events. */
struct FNavigationMeshActivity
{
	int32 Pathfinds = 0;
	int32 TilesRebuilt = 0;
	/** True once the recording holds a built tile of this navmesh, so an empty navmesh stays false. */
	bool bHasTiles = false;

	int32 GetTotal() const
	{
		return Pathfinds + TilesRebuilt;
	}

	bool HasActivity() const
	{
		return GetTotal() > 0;
	}

	/** A navmesh is in use when the recording has tiles for it or any pathfind or tile rebuild. */
	bool IsUsed() const
	{
		return bHasTiles || HasActivity();
	}
};

/**
 * Keeps the navmesh dropdown, the Rewind Debugger toolbar and the Rewind Debugger's selected track from undoing each
 * other. A change a side makes is remembered, so the other side applies it once and never sends it back.
 */
struct FNavigationMeshSyncGuard
{
	/** The navmesh the user last picked or the selected track last changed to. */
	uint64 LastSyncedId = 0;
	/** The navmesh the selected track named when it was last looked at. */
	uint64 LastObservedTrackId = 0;

	/** True once when the selected track changed to a navmesh that neither the guard nor the model already holds. */
	bool ShouldApplyTrackSelection(uint64 TrackMeshId, uint64 SelectedMeshId)
	{
		if (TrackMeshId == LastObservedTrackId)
		{
			return false;
		}

		LastObservedTrackId = TrackMeshId;
		if (TrackMeshId == 0)
		{
			// The user picked something that is not a navmesh, so no navmesh is the current pick any more.
			LastSyncedId = 0;
			return false;
		}

		if (TrackMeshId == LastSyncedId)
		{
			return false;
		}

		LastSyncedId = TrackMeshId;
		return TrackMeshId != SelectedMeshId;
	}

	/** Records a user pick; true when the Rewind Debugger still shows another track and must be told. */
	bool NotePick(uint64 PickedId, uint64 TrackMeshId)
	{
		if (PickedId == 0)
		{
			return false;
		}

		LastSyncedId = PickedId;
		return PickedId != TrackMeshId;
	}
};

/** One navmesh as the dropdown and the toolbar list it. */
struct FNavigationMeshEntry
{
	RewindDebugger::FObjectId ObjectId;
	uint64 WorldId = 0;
	FString Name;
	/** " (Server)" or " (Client 2)", or empty when the recorded world has no network role. */
	FString NetLabel;
	FNavigationMeshActivity Activity;

	FString GetLabel() const;
};

namespace UE::Navigation::Rewind
{
	inline constexpr ANSICHAR NavigationObjectDetailsTrackName[] = "NavigationObjectDetails";

	/** Returns the selected navmesh object track's ID for deciding whether a pick needs to select that track. */
	uint64 GetMeshTrackIdForPick(const ::RewindDebugger::FRewindDebuggerTrack* Track);

	/** " (Server)" for server worlds and " (Client N)" for clients, N counting from 1; empty for other roles. */
	FString GetNetModeLabel(ENavigationRecordedWorldRole Role, int32 ClientNumber);

	/**
	 * "14 pathfinds, 3 tiles rebuilt (since start)": counts since recording start. Each part is left out when its count is zero,
	 * and the text is empty without activity.
	 */
	FString GetActivityText(const FNavigationMeshActivity& Activity);

	/** Navmeshes with recorded activity first and the busiest first; ties sort by name, then id. */
	void SortMeshEntries(TArray<FNavigationMeshEntry>& Entries);

	/** The text after "Navigation:" on the toolbar button: the name without its outer path, kept short. */
	FString GetShortMeshName(const FString& Name);

	/**
	 * Lists the model's navmeshes sorted busiest first; bEligibleOnly keeps those of the selected world and bUsedOnly
	 * keeps those the recording has tiles, pathfinds or tile rebuilds for. KeepMeshId stays listed even when unused.
	 */
	void GatherMeshEntries(const FNavigationEventReadModel& Model, bool bEligibleOnly, TArray<FNavigationMeshEntry>& OutEntries,
		bool bUsedOnly = false, uint64 KeepMeshId = 0);

	/**
	 * The navmesh choices both navmesh dropdowns show, so their entries and counts always match: the used navmeshes of
	 * the selected world, plus SelectedMeshId even when it is unused.
	 */
	void GatherNavmeshChoices(const FNavigationEventReadModel& Model, uint64 SelectedMeshId, TArray<FNavigationMeshEntry>& OutEntries);

	/**
	 * The dump line of one navmesh: name, last recorded active tiles (-1 when no Info row carried a
	 * count), whether the recording holds a built tile, the pathfinds attributed by identity, tiles rebuilt, polygon
	 * snapshots at the cursor time and whether the dropdown lists it as used.
	 */
	FString FormatMeshDumpLine(const FNavigationEventReadModel& Model, const FNavigationMeshEntry& Entry, int32 PolygonSnapshots);

	/**
	 * Applies a navmesh the user picked in the dropdown or the toolbar: selects it in the model and, when the Rewind
	 * Debugger shows another track, selects the navmesh's track there.
	 */
	void PickMesh(FNavigationEventReadModel& Model, const ::RewindDebugger::FObjectId& ObjectId);
}
