// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#include "UObject/NameTypes.h"

// TraceInsightsCore
#include "InsightsCore/ViewModels/IBarGraphSegment.h"

// TraceInsights
#include "Insights/Widgets/SMajorTabWindow.h"
#include "Insights/Widgets/IObjectProfilerMemoryView.h"

namespace UE::Insights
{
	class SSegmentedBarGraph;
}

namespace UE::Insights::Metrics
{
	class SMetricsCollectionView;
}

namespace UE::Insights::ObjectProfiler
{

class SObjectTableTreeView;
class SObjectDetailsView;

struct FObjectProfilerTabs
{
	// Tab identifiers
	static const FName ObjectTableTreeViewId;
	static const FName ObjectDetailsViewId;
	static const FName SnapshotMetricsViewId;
};

extern TRACEINSIGHTS_API const FName ObjectProfilerTabId;

////////////////////////////////////////////////////////////////////////////////////////////////////

/** Implements the Object Insights window. */
class SObjectProfilerWindow : public ::Insights::SMajorTabWindow, public IObjectProfilerMemoryView
{
public:

	/** Default constructor. */
	SObjectProfilerWindow();

	/** Virtual destructor. */
	virtual ~SObjectProfilerWindow();

	SLATE_BEGIN_ARGS(SObjectProfilerWindow) {}
	SLATE_END_ARGS()

	virtual void Reset() override;

	/** Constructs this widget. */
	void Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const TSharedPtr<SWindow>& ConstructUnderWindow);

	virtual void SetAssetInfoProvider(TSharedPtr<IAssetInfoProvider> InAssetInfoProvider) override;

	TSharedPtr<SObjectTableTreeView> GetObjectTableTreeView() const { return ObjectTableTreeView; }
	TSharedPtr<SObjectDetailsView> GetObjectDetailsView() const { return ObjectDetailsView; }

	void ShowHideSegmentedBarGraph(bool bOnOff) { bIsSegmentedBarGraphVisible = bOnOff; }

	const TArray<TSharedPtr<IBarGraphSegment>>& GetSegments() const { return Segments; }
	/** Replaces the Estimated Memory Breakdown segments and refreshes the bar. Game thread only. */
	void SetSegments(TArray<TSharedPtr<IBarGraphSegment>> InSegments);
	TSharedPtr<SSegmentedBarGraph> GetSegmentedBarGraph() const { return SegmentedBarGraph; }

	const FName& GetLogListingName() const { return LogListingName; }

	virtual TSharedRef<SWidget> GetWidget() override { return SharedThis(this); }

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

protected:
	virtual const TCHAR* GetAnalyticsEventName() const override;
	virtual TSharedRef<FWorkspaceItem> CreateWorkspaceMenuGroup() override;
	virtual void RegisterTabSpawners() override;
	virtual TSharedRef<FTabManager::FLayout> CreateDefaultTabLayout() const override;
	virtual TSharedRef<SWidget> CreateToolbar(TSharedPtr<FExtender> Extender) override;

private:
	TSharedRef<SDockTab> SpawnTab_ObjectTableTreeView(const FSpawnTabArgs& Args);
	void OnTabClosed_ObjectTableTreeView(TSharedRef<SDockTab> TabBeingClosed);

	TSharedRef<SDockTab> SpawnTab_ObjectDetailsView(const FSpawnTabArgs& Args);
	void OnTabClosed_ObjectDetailsView(TSharedRef<SDockTab> TabBeingClosed);

	TSharedRef<SDockTab> SpawnTab_SnapshotMetricsView(const FSpawnTabArgs& Args);
	void OnTabClosed_SnapshotMetricsView(TSharedRef<SDockTab> TabBeingClosed);

	/** Filters the Objects table to the clicked segment's categories, or clears the filter when the segment is highlighted; with Ctrl, toggles the segment's categories in the filter. */
	void HandleSegmentClicked(int32 SegmentIndex);

	/** The bar is collapsed while no grouping updates it, so it never shows stale segments; a hint takes its place. */
	EVisibility GetSegmentedBarGraphVisibility() const;
	EVisibility GetSegmentedBarGraphHintVisibility() const;
	FText GetSegmentedBarGraphHintText() const;
	EVisibility GetClearCategoryFilterVisibility() const;
	void ClearCategoryFilter();

private:
	TSharedPtr<IAssetInfoProvider> AssetInfoProvider;

	/** The Objects table tree view widget */
	TSharedPtr<SObjectTableTreeView> ObjectTableTreeView;

	/** The Object Details panel widget */
	TSharedPtr<SObjectDetailsView> ObjectDetailsView;

	/** The Snapshot Metrics panel widget */
	TSharedPtr<Metrics::SMetricsCollectionView> SnapshotMetricsView;

	/** The name of the Object Insights log listing. */
	FName LogListingName;

	TSharedPtr<SSegmentedBarGraph> SegmentedBarGraph;
	bool bIsSegmentedBarGraphVisible = true;
	TArray<TSharedPtr<IBarGraphSegment>> Segments;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
