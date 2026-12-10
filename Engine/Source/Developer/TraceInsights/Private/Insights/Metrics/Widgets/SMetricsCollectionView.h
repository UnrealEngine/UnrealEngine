// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "Containers/Array.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

// TraceInsights
#include "Insights/Metrics/ViewModels/MetricsTable.h"

class FMenuBuilder;
class SHeaderRow;

namespace UE::Insights::Metrics
{

struct FMetricsViewInput
{
	/** Metrics collection to show (IMetricsProvider::FindCollection); 0 when there is none. */
	uint32 CollectionId = 0;
	TArray<FExtraMetric> ExtraMetrics;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Lists the metrics of one collection, plus values computed by the caller. The caller pushes its selection. */
class SMetricsCollectionView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SMetricsCollectionView) {}
		SLATE_ARGUMENT(FText, NoSelectionText)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void Reset();

	/**
	 * Call when the caller's selection changes. While the session is being analyzed, the view also rebuilds when the
	 * collection completes or gains metrics.
	 */
	void SetInput(FMetricsViewInput InInput);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	void RebuildRows();

	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FMetricRow> InRow, const TSharedRef<STableViewBase>& OwnerTable);

	FReply Copy_OnClicked() const;
	bool Copy_IsEnabled() const;

	EVisibility GetEmptyMessageVisibility() const;
	FText GetEmptyMessageText() const;

	TSharedRef<SWidget> HeaderRow_GenerateColumnMenu(FName ColumnId);
	void HeaderRow_BuildViewColumnMenu(FMenuBuilder& MenuBuilder);
	bool CanHideColumn(FName ColumnId) const;
	bool IsColumnVisible(FName ColumnId) const;
	void ToggleColumnVisibility(FName ColumnId);
	void ShowAllColumns();
	void ResetColumnsToDefault();

private:
	TSharedPtr<SHeaderRow> HeaderRow;
	TSharedPtr<SListView<TSharedPtr<FMetricRow>>> ListView;
	TArray<TSharedPtr<FMetricRow>> Rows;
	FMetricsViewInput Input;
	bool bHasInput = false;
	/** Set while the shown collection can still change. Only a change in its number of metrics is detected, not updated values. */
	bool bIsWatchingCollection = false;
	/** Traced metrics in the shown collection, or INDEX_NONE if it was not found (yet). */
	int32 DisplayedNumTracedMetrics = INDEX_NONE;
	FText NoSelectionText;
	bool bIsSimplifiedMode = false;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::Metrics
