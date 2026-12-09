// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationEventReadModel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FNavigationPolygonControlStatus;
class SNavigationPathfindingBrowser;
class SVerticalBox;
class STextBlock;
template <typename OptionType> class SComboBox;

struct FNavigationMeshChoice
{
	uint64 SessionGeneration = 0;
	uint64 WorldId = 0;
	RewindDebugger::FObjectId ObjectId;
	FString Label;
	/** The name with its network role and activity, before a removal note is added to Label. */
	FString BaseLabel;
};

/** What a click on an Events row shows: the tile the viewport card pins, and the bounds the camera moves to. */
struct FNavigationEventFocus
{
	uint64 NavDataId = 0;
	FNavigationTileKey Tile;
	FBox Bounds = FBox(ForceInit);
	/** False when the row names no tile that exists at its time; the cursor still moves. */
	bool bTile = false;
};

/** Creator-facing navigation state and event history at the Rewind cursor: a fixed header above Issues, Dirty and Events tabs. */
class SNavigationDetails : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationDetails)
	{
	}
		SLATE_ARGUMENT(TSharedPtr<FNavigationEventReadModel>, Model)
		SLATE_ARGUMENT(RewindDebugger::FObjectId, ObjectId)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);
	/** The event text used by both the list and its search filter. */
	static FString GetEventDisplayText(const FNavigationEventRow& Row, FLinearColor* OutColor = nullptr);
	/** The status badge of a completed recording: what was recorded, not what the switch will do next. */
	static FText GetCompletedRecordingWord(uint64 TotalSnapshots);
	/** "Recorded N tile snapshots." or "No polygons recorded." */
	static FText GetCompletedRecordingFacts(uint64 TotalSnapshots);
	/** "Next recording: ..." line that tells what the recording switch does when recording starts again. */
	static FText GetNextRecordingText(const FNavigationPolygonControlStatus& Status);
	/**
	 * Maps an Events row to its item, read from State at the row's time. Polygons, Rebuilt and other tile rows name their tile,
	 * Issues rows the issue's tile, and Dirty rows the first marked tile, with the focus the card's Dirty Focus uses.
	 */
	static FNavigationEventFocus GetEventFocus(const FNavigationEventRow& Row, const FNavigationCursorState& State);
	void CollectDiagnostics(bool bDiagnosticsEnabled, TArray<FString>& OutLines) const;
	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;
	/** Replaces the Baseline rows of each recording start with one divider row. Rows are sorted newest first, before and after. */
	static void AddDividers(TArray<TSharedPtr<FNavigationEventRow>>& Rows);
	/**
	 * Replaces the dividers in Rows with equal ones from InOutDividers, so the list keeps their widgets, then stores the
	 * dividers now shown in InOutDividers.
	 */
	static void KeepDividers(TArray<TSharedPtr<FNavigationEventRow>>& Rows, TArray<TSharedPtr<FNavigationEventRow>>& InOutDividers);
	/** Splits Rows into the Events list and the engine (polygon) list. */
	static void SplitEventRows(TConstArrayView<TSharedPtr<FNavigationEventRow>> Rows,
		TArray<TSharedPtr<FNavigationEventRow>>& OutEventRows, TArray<TSharedPtr<FNavigationEventRow>>& OutEngineRows);
	/**
	 * Sets Rows to Sources newest first. A row whose source keeps its path and spawn state is updated in place, so the list
	 * keeps its widgets; their columns read the shared summary.
	 */
	static void UpdateSourceRows(TArray<TSharedPtr<FNavigationDirtySourceSummary>>& Rows,
		TMap<FString, FNavigationDirtySourceSummary>&& Sources);

private:
	friend class FNavigationDetailsRegressionTest;
	/**
	 * True when a refresh can wait: the cursor follows a live recording, the user changed no selection, and the last
	 * refresh is younger than RefreshSeconds. A zero RefreshSeconds never defers.
	 */
	static bool CanDeferLiveRefresh(bool bFollowingLive, bool bSelectionChanged, double Now, double LastRefreshTime,
		double RefreshSeconds);
	/** The live refresh interval for a configured interval and the duration of the last refresh. */
	static double GetLiveRefreshSeconds(double ConfiguredSeconds, double LastRefreshSeconds);
	static bool IsRequestRelatedToEvent(const FNavigationDirtyRequest& Request, const FNavigationEventRow& Row);

	enum class EDetailsTab : uint8
	{
		Issues, Dirty, Events, Count
	};

	bool IsSelected(uint64 NavDataId) const;
	void RefreshRows();
	/** Rebuilds issue cards only when the shown issues change, and updates source rows in place by source name. */
	void RefreshIssuesAndSources();
	void OnMeshSelected(TSharedPtr<FNavigationMeshChoice> Choice, ESelectInfo::Type SelectInfo);
	void OnFilterChanged(const FText& Text);
	/** Moves the cursor to the row's time, pins its item in the viewport card and moves the camera there. */
	void OnEventClicked(TSharedPtr<FNavigationEventRow> Row);
	/** Shows only the source's events and boxes; an empty source clears the filter. */
	void SelectSource(const FString& Source);
	TSharedRef<ITableRow> GenerateRow(TSharedPtr<FNavigationEventRow> Row,
		const TSharedRef<STableViewBase>& Owner);
	TSharedRef<ITableRow> GenerateSourceRow(TSharedPtr<FNavigationDirtySourceSummary> Source,
		const TSharedRef<STableViewBase>& Owner);
	/** Focus bounds of a source's newest request in the selected navmeshes; scans tiles, so it runs only on click. */
	FBox GetSourceFocusBounds(const FString& Source) const;
	FText GetSelectionText() const;
	FText GetPolygonStatusWord() const;
	FText GetPolygonStatusSentence() const;
	/** True once the recording ended and its analysis finished, so the status describes what was recorded. */
	bool IsCompletedSession() const;
	int32 GetCount(int32 Index) const;
	bool IsCurrentSession() const;
	/** Like IsCurrentSession, but uses the model's generation: text attributes update before Tick refreshes the cached one. */
	bool IsModelSessionCurrent() const;
	FText GetWorldLabel() const;
	FText GetWorldHint() const;

	TSharedPtr<FNavigationEventReadModel> Model;
	RewindDebugger::FObjectId SelectedObjectId;
	uint64 WorldId = 0;
	uint64 CachedRevision = MAX_uint64;
	uint64 CachedRegistryRevision = MAX_uint64;
	uint64 CachedSessionGeneration = 0;
	uint64 CachedEligibleMeshesRevision = MAX_uint64;
	/** The model revision the dropdown order was last checked at, since activity counts change its order. */
	uint64 CachedMeshChoicesRevision = MAX_uint64;
	/** The selected navmesh the dropdown list was built for, since an unused navmesh is listed only while selected. */
	uint64 CachedMeshChoicesSelection = MAX_uint64;
	/** Whether the last row refresh read a cursor at the end of a live recording. */
	bool bLastReadAtLiveTail = false;
	double LastLiveRefreshTime = -DBL_MAX;
	double LastRefreshSeconds = 0.;
	TSharedPtr<STextBlock> WorldLabel;
	TSharedPtr<STextBlock> WorldHint;
	FNavigationCursorState CursorState;
	FString TextFilter;
	FString LastSource;
	/** Polygons rows are recorded but start hidden; the Polygons chip shows them. */
	int32 EventChips = 7;
	/** Rows each event chip would show with every other filter applied. */
	int32 ChipCounts[4] = {};
	EDetailsTab SelectedTab = EDetailsTab::Dirty;
	int32 IssueCount = 0;
	FNavigationPathfindingCounts PathfindingCounts;
	/** Waiting, rebuilding and recently rebuilt tile columns of the shown navmeshes at the cursor. */
	int32 TileCounts[3] = {};
	TArray<TSharedPtr<FNavigationMeshChoice>> MeshChoices;
	TArray<TSharedPtr<FNavigationEventRow>> FilteredRows;
	TArray<TSharedPtr<FNavigationEventRow>> VisibleEventRows;
	TArray<TSharedPtr<FNavigationEventRow>> EngineEventRows;
	TArray<TSharedPtr<FNavigationDirtySourceSummary>> SourceRows;
	TSharedPtr<SComboBox<TSharedPtr<FNavigationMeshChoice>>> MeshSelector;
	TSharedPtr<SListView<TSharedPtr<FNavigationEventRow>>> EventList;
	TSharedPtr<SListView<TSharedPtr<FNavigationEventRow>>> EngineEventList;
	TSharedPtr<SListView<TSharedPtr<FNavigationDirtySourceSummary>>> SourceList;
	TSharedPtr<SVerticalBox> IssuesPanel;
	TSharedPtr<SNavigationPathfindingBrowser> PathfindingBrowser;
	/** Identifies the shown issue cards, so they are rebuilt only when it changes. */
	uint32 IssuesKey = 0;
	int32 IssueBuilds = 0;
	/** Dividers kept across refreshes so their list rows are not regenerated. */
	TArray<TSharedPtr<FNavigationEventRow>> DividerRows;
	double DroppedRecords = 0.;
	uint64 PolygonSnapshots = 0;
	/** Polygon snapshots in the whole recording; only read for a completed session. */
	uint64 PolygonSnapshotsTotal = 0;
	double NextDroppedCheck = 0.;
};
