// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Internationalization/Text.h"
#include "Math/Color.h"
#include "NiagaraRangeStats.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class SHeaderRow;
class STextBlock;

namespace UE::NiagaraInsights
{

class FNiagaraTimingViewSession;

using FNiagaraSystemStatsPtr = TSharedPtr<FNiagaraSystemStats>;

/** One row of a table: a system's stats plus its rank under that table's sort metric. */
struct FNiagaraStatsRow
{
	FNiagaraSystemStatsPtr Stats;
	int32 Rank = 0;
};

using FNiagaraStatsRowPtr = TSharedPtr<FNiagaraStatsRow>;

/** One column of a table, bound to the metric whose value it shows. */
struct FNiagaraStatsColumnDesc
{
	FName Id;
	FText Label;
	FText Tooltip;
	ENiagaraStatMetric Metric = ENiagaraStatMetric::Count;
	ENiagaraStatUnit Unit = ENiagaraStatUnit::Count;
	/** Breakdown columns, hidden until the user asks for detailed costs. */
	bool bIsDetail = false;
};

/** One table: what it ranks by, and what it shows alongside. */
struct FNiagaraStatsTableDesc
{
	FText Title;
	FLinearColor HeaderColor = FLinearColor::White;
	ENiagaraStatMetric SortMetric = ENiagaraStatMetric::Count;
	TArray<FNiagaraStatsColumnDesc> Columns;
};

/** A single ranked table. The aggregation mode and detail toggle are owned by the parent view and pushed in. */
class SNiagaraStatsTable : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatsTable) {}
		SLATE_ARGUMENT(const FNiagaraStatsTableDesc*, Desc)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void Refresh(const TArray<FNiagaraSystemStatsPtr>& Systems, ENiagaraStatMode Mode, bool bShowDetail, int32 MaxRows);

private:
	TSharedRef<ITableRow> OnGenerateRow(FNiagaraStatsRowPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void RebuildColumns(ENiagaraStatMode Mode, bool bShowDetail);

	const FNiagaraStatsTableDesc* Desc = nullptr;
	TArray<FNiagaraStatsRowPtr> Rows;
	TSharedPtr<SListView<FNiagaraStatsRowPtr>> ListView;
	TSharedPtr<SHeaderRow> HeaderRow;
	ENiagaraStatMode CurrentMode = ENiagaraStatMode::Total;
	bool bDetailColumnsVisible = false;
};

/**
 * Ranks Niagara system assets over the time range selected in the Timing view, across tables for instances, game
 * thread, render thread, GPU and memory.
 */
class SNiagaraRangeStatsView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraRangeStatsView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraRangeStatsView();

private:
	TSharedRef<SWidget> MakeRangeHeaderBar();
	TSharedRef<SWidget> MakeOptionsBar();
	TSharedRef<SWidget> MakeStatsSection(const FNiagaraStatsTableDesc& TableDesc, int32 TableIndex);

	void RebuildStats(double StartTime, double EndTime);
	void ClearStats();
	void RefreshTables();

	ENiagaraStatMode GetMode() const { return Mode; }
	void SetMode(ENiagaraStatMode InMode);

	int32 GetMaxRows() const { return MaxRows; }
	void SetMaxRows(int32 InMaxRows);

	ECheckBoxState GetShowDetailState() const;
	void OnShowDetailChanged(ECheckBoxState NewState);

	void TryBindToActiveSession();
	void RefreshFromSession(const FNiagaraTimingViewSession& Session);
	void OnNiagaraTimingSessionBegun(FNiagaraTimingViewSession& Session);
	void OnNiagaraTimingSessionEnded(FNiagaraTimingViewSession& Session);
	void OnTimingRangeChanged(double StartTime, double EndTime);
	void UnbindCurrentSession();

	FNiagaraTimingViewSession* BoundSession = nullptr;
	FDelegateHandle RangeChangedHandle;

	/** Shared by every table; each holds its own ranking of these same entries. */
	TArray<FNiagaraSystemStatsPtr> Systems;
	int32 NumFramesGT = 0;
	int32 NumFramesRT = 0;

	TArray<TSharedPtr<SNiagaraStatsTable>> Tables;
	TSharedPtr<STextBlock> RangeTextWidget;
	TSharedPtr<STextBlock> FrameCountWidget;

	ENiagaraStatMode Mode = ENiagaraStatMode::Total;
	int32 MaxRows = 5;
	bool bShowDetail = false;
};

} // namespace UE::NiagaraInsights
