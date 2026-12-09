// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "NiagaraSoloReport.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

class STextBlock;

namespace UE::NiagaraInsights
{

class FNiagaraTimingViewSession;

using FSoloAssetReportPtr = TSharedPtr<FSoloAssetReport>;

/**
 * Lists every Niagara system asset that needed solo mode in the time range selected in the Timing Profiler,
 * ranked so that instances still in solo at the end of the range come first.
 */
class SNiagaraSoloView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSoloView) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SNiagaraSoloView();

private:
	TSharedRef<SWidget> MakeRangeHeaderBar();
	TSharedRef<SHeaderRow> MakeHeaderRow();

	TSharedRef<ITableRow> OnGenerateRow(FSoloAssetReportPtr Item, const TSharedRef<STableViewBase>& OwnerTable);

	void RebuildReport(double StartTime, double EndTime);
	void ClearReport();
	void SortRows();

	EColumnSortMode::Type GetColumnSortMode(FName ColumnId) const;
	void OnColumnSortModeChanged(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type NewSortMode);

	void TryBindToActiveSession();
	void OnNiagaraTimingSessionBegun(FNiagaraTimingViewSession& Session);
	void OnNiagaraTimingSessionEnded(FNiagaraTimingViewSession& Session);
	void OnTimingRangeChanged(double StartTime, double EndTime);
	void RefreshFromSession(const FNiagaraTimingViewSession& Session);
	void UnbindCurrentSession();

	TArray<FSoloAssetReportPtr> Rows;
	TSharedPtr<SListView<FSoloAssetReportPtr>> ListView;
	TSharedPtr<STextBlock> RangeTextWidget;
	TSharedPtr<STextBlock> SummaryTextWidget;
	TSharedPtr<STextBlock> TotalsTextWidget;

	FName SortColumnId;
	EColumnSortMode::Type SortMode = EColumnSortMode::Descending;

	FNiagaraTimingViewSession* BoundSession = nullptr;
	FDelegateHandle RangeChangedHandle;
};

} // namespace UE::NiagaraInsights
