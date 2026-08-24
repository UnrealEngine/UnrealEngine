// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"
#include "CommonUIToolsetTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

class FStructOnScope;
class IStructureDetailsView;
class ITableRow;
class STableViewBase;
struct FSlateIcon;

/**
 * Editor tab: live view of the CommonUI event logger with logging controls, filters and a
 * per-event detail panel.
 *
 * Reads the event logger singleton in-process rather than going through UCommonUIToolset, so the same
 * buffer backs both this window and the AI tools; either can start, stop or clear and the other
 * follows. Callstacks are symbolicated only for the selected event, matching the tools' behavior of
 * paying that cost per-inspection instead of per-event.
 */
class SCommonUIEventLogWindow : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCommonUIEventLogWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	using FEntryPtr = TSharedPtr<FCommonUIEvent>;

	TSharedRef<ITableRow> OnGenerateRow(FEntryPtr Item, const TSharedRef<STableViewBase>& Owner);
	void OnSelectionChanged(FEntryPtr Item, ESelectInfo::Type SelectInfo);
	EActiveTimerReturnType TickRefresh(double InCurrentTime, float InDeltaTime);

	/** Append entries with Seq > LastSeenSeq, resynchronizing if the buffer was reset underneath us. */
	void PullNewEntries();
	void RebuildVisible();
	bool PassesFilter(const FCommonUIEvent& Entry) const;

	/** Drop accumulated rows and re-anchor, so a (re)start or clear from anywhere leaves no stale view. */
	void ResetAccumulation();

	void OnStartLogging();
	void OnStopLogging();
	void OnClearLog();

	bool IsLoggingChecked() const;
	FText GetLogToggleLabel() const;
	FSlateIcon GetLogToggleIcon() const;
	void OnToggleLogging();

	TSharedRef<SWidget> MakeFilterMenu();

	/** Players the filter menu offers, in a stable order: those in the log, those live, plus the active one. */
	void GatherFilterablePlayers(TArray<FCommonUIPlayerId>& OutPlayers) const;

	TSharedRef<SWidget> MakeOptionsMenu();
	TSharedRef<SWidget> BuildToolbar();

	FText GetStatusText() const;
	FText GetCallstackText() const;

	EColumnSortMode::Type GetSortModeForColumn(FName ColumnId) const;
	void OnColumnSort(EColumnSortPriority::Type Priority, const FName& ColumnId, EColumnSortMode::Type NewMode);
	void SaveColumnConfig() const;
	void LoadColumnConfig();
	void OnHiddenColumnsChanged();

	TArray<FEntryPtr> AllEntries;
	TArray<FEntryPtr> VisibleEntries;
	int64 LastSeenSeq = -1;
	/** Last event logger GetNextSeq() processed; a change means events arrived since the last pull. */
	int64 LastNextSeq = -1;
	/** Last event logger GetEpoch() processed; a change means the accumulated rows are from a dead session. */
	int64 LastEpoch = -1;
	TSharedPtr<SListView<FEntryPtr>> ListView;
	TSharedPtr<SHeaderRow> HeaderRow;
	FName SortColumn = FName(TEXT("Seq"));
	bool bSortAscending = true;
	/** Timestamp of the first retained row; the Time column is shown relative to it. */
	double BaseTimeSeconds = 0.0;
	TArray<FName> HiddenColumnsCfg;

	/** Indexed by (int32)ECommonUIToolsetEventType; initialized in Construct. */
	TBitArray<> EnabledTypes;
	FString SearchLower;
	/** Player whose rows are shown; an invalid id means all of them. */
	FCommonUIPlayerId FilterPlayerId;

	int32 PendingBufferSize = CommonUIToolsetTypes::DefaultEventBufferSize;
	bool bCaptureCallstacks = true;

	FCommonUIEvent SelectedEvent;
	bool bHasSelected = false;

	TSharedPtr<IStructureDetailsView> DetailsView;
	TSharedPtr<FStructOnScope> DetailStruct;
};
