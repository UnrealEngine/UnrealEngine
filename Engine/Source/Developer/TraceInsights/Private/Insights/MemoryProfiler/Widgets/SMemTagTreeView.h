// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

// TraceInsights
#include "Insights/Table/Widgets/SSessionTableTreeView.h"
#include "Insights/MemoryProfiler/ViewModels/MemoryTag.h"
#include "Insights/MemoryProfiler/ViewModels/MemTagTable.h"

namespace UE::Insights::MemoryProfiler
{

class FMemTagNode;
class FMemoryGraphTrack;
class FMemorySharedState;
class SMemoryProfilerWindow;

////////////////////////////////////////////////////////////////////////////////////////////////////
/**
 * A custom widget used to display the list of LLM tags and their aggregated stats.
 */
class SMemTagTreeView : public SSessionTableTreeView
{
public:
	enum class EInvestigationMode
	{
		Default,
		Diff,
		MinMax,

		Count
	};

public:
	/** Default constructor. */
	SMemTagTreeView();

	/** Virtual destructor. */
	virtual ~SMemTagTreeView();

	SLATE_BEGIN_ARGS(SMemTagTreeView) {}
	SLATE_END_ARGS()

	/**
	 * Converts profiler window weak pointer to a shared pointer and returns it.
	 * Make sure the returned pointer is valid before trying to dereference it.
	 */
	TSharedPtr<SMemoryProfilerWindow> GetProfilerWindow() const
	{
		return ProfilerWindowWeakPtr.Pin();
	}

	/**
	 * Construct this widget
	 * @param InArgs - The declaration data for this widget
	 */
	void Construct(const FArguments& InArgs, TSharedPtr<SMemoryProfilerWindow> InProfilerWindow);

	virtual TSharedPtr<SWidget> ConstructFilterToolbar() override;
	virtual TSharedPtr<SWidget> ConstructToolbar() override;
	virtual TSharedPtr<SWidget> ConstructExtraToolbar() override;
	virtual TSharedPtr<SWidget> ConstructFooter() override;

	TSharedPtr<FMemTagTable> GetMemTagTable()
	{
		return StaticCastSharedPtr<FMemTagTable>(GetTable());
	}

	TSharedPtr<const FMemTagTable> GetMemTagTable() const
	{
		return StaticCastSharedPtr<const FMemTagTable>(GetTable());
	}

	virtual void Reset();

	/**
	 * Ticks this widget.  Override in derived classes, but always call the parent implementation.
	 *
	 * @param  AllottedGeometry The space allotted for this widget
	 * @param  InCurrentTime  Current absolute real time
	 * @param  InDeltaTime  Real time passed since last tick
	 */
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/**
	 * Rebuilds the tree (if necessary).
	 * @param bResync - If true, it forces a resync with list of LLM tags from Analysis, even if the list did not changed since last sync.
	 */
	virtual void RebuildTree(bool bResync);

	void UpdateStats();

	////////////////////////////////////////////////////////////////////////////////////////////////////

	TSharedPtr<FMemTagNode> GetMemTagNode(FMemoryTagId MemTagId) const
	{
		return MemTagNodesIdMap.FindRef(MemTagId);
	}
	void SelectMemTagNode(FMemoryTagId MemTagId);

	////////////////////////////////////////////////////////////////////////////////////////////////////

protected:
	virtual void InternalCreateGroupings() override;

	virtual void ExtendMenu(TSharedRef<FExtender> Extender) override;

	virtual bool HasCustomNodeFilter() const override;
	virtual bool FilterNodeCustom(const FTableTreeNode& InNode) const override;

	virtual void TreeView_OnMouseButtonDoubleClick(FTableTreeNodePtr NodePtr) override;
	virtual void TreeView_OnSelectionChanged(FTableTreeNodePtr SelectedItem, ESelectInfo::Type SelectInfo) override;

private:
	TSharedRef<SWidget> ConstructFilteringWidgetArea();
	TSharedRef<SWidget> ConstructTracksMiniToolbar();

	void UpdateSelectionStatsText();
	FText GetNumSelectedTagsText() const { return NumSelectedTagsText; }
	FText GetSelectedTagsText() const { return SelectedTagsText; }
	FText GetSelectionSizeAText() const { return SelectionSizeAText; }
	FText GetSelectionSizeBText() const { return SelectionSizeBText; }
	FText GetSelectionDiffText() const { return SelectionDiffText; }

	void InitAvailableViewPresets();

	void UpdateStatsInternal();

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Context Menu

	void ExtendMenuBeforeMisc(FMenuBuilder& MenuBuilder);
	void ExtendMenuCreateGraphTracks(FMenuBuilder& MenuBuilder);
	void ExtendMenuRemoveGraphTracks(FMenuBuilder& MenuBuilder);
	void ExtendMenuAfterMisc(FMenuBuilder& MenuBuilder);

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Trackers' Filter

	TSharedRef<SWidget> MakeTrackersMenu();
	void CreateTrackersMenuSection(FMenuBuilder& MenuBuilder);

	void ToggleTracker(FMemoryTrackerId InTrackerId);
	bool IsTrackerChecked(FMemoryTrackerId InTrackerId) const;

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Tag Set Selection

	void TagSet_OnSelectionChanged(TSharedPtr<FMemoryTagSetId> NewTagSet, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> TagSet_OnGenerateWidget(TSharedPtr<FMemoryTagSetId> InTagSet) const;
	FText TagSet_GetSelectedText() const;

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Misc

	bool CanLoadReportXML() const;
	void LoadReportXML();

	FReply ShowAllTracks_OnClicked();
	FReply HideAllTracks_OnClicked();

	void TryCreateGraphTrackForNode(FMemorySharedState& SharedState, const FBaseTreeNode& Node) const;
	void TryRemoveGraphTrackForNode(FMemorySharedState& SharedState, const FBaseTreeNode& Node) const;

	// Create memory graph tracks for selected LLM tag(s)
	bool CanCreateGraphTracksForSelectedMemTags() const;
	void CreateGraphTracksForSelectedMemTags();

	// Create memory graph tracks for filtered LLM tags
	bool CanCreateGraphTracksForFilteredMemTags() const;
	void CreateGraphTracksForFilteredMemTags();

	// Create all memory graph tracks
	bool CanCreateAllGraphTracks() const;
	void CreateAllGraphTracks();

	// Remove memory graph tracks for selected LLM tag(s)
	bool CanRemoveGraphTracksForSelectedMemTags() const;
	void RemoveGraphTracksForSelectedMemTags();

	// Remove all memory graph tracks
	bool CanRemoveAllGraphTracks() const;
	void RemoveAllGraphTracks();

	// Generate new color for selected LLM tag(s)
	bool CanGenerateColorForSelectedMemTags() const;
	void GenerateColorForSelectedMemTags() const;

	// Edit color for selected LLM tag(s)
	bool CanEditColorForSelectedMemTags() const;
	void EditColorForSelectedMemTags();

	void SetColorToNode(FMemTagNode& MemTagNode, FLinearColor CustomColor, bool bSetRandomColor) const;
	FLinearColor GetEditableColor() const;
	void SetEditableColor(FLinearColor NewColor);
	void ColorPickerCancelled(FLinearColor OriginalColor);

private:
	/** A weak pointer to the Memory Insights window. */
	TWeakPtr<SMemoryProfilerWindow> ProfilerWindowWeakPtr;

	//////////////////////////////////////////////////
	// Tree Nodes

	/** The serial number of the memory tag list maintained by the MemorySharedState object (updated last time we have synced MemTagNodes with it). */
	uint32 LastMemoryTagListSerialNumber = 0;

	/** All LLM tag nodes, stored as FMemoryTagId -> TSharedPtr<FMemTagNode>. */
	TMap<FMemoryTagId, TSharedPtr<FMemTagNode>> MemTagNodesIdMap;

	//////////////////////////////////////////////////
	// Filters

	TSharedPtr<SComboBox<TSharedPtr<FMemoryTracker>>> TrackerComboBox;

	/** Filter the LLM tags by tracker. */
	uint64 TrackersFilter = uint64(-1);

	/** Filter the LLM tags by tag set. */
	FMemoryTagSetId TagSetFilter = FMemoryTagSet::DefaultTagSetId;
	TArray<TSharedPtr<FMemoryTagSetId>> AvailableTagSets;

	//////////////////////////////////////////////////

	FText NumSelectedTagsText;
	FText SelectedTagsText;
	FText SelectionSizeAText;
	FText SelectionSizeBText;
	FText SelectionDiffText;

	FLinearColor EditableColorValue;

	//////////////////////////////////////////////////

	EInvestigationMode Mode = EInvestigationMode::Default;

	// A, B, B-A
	double TimeMarkerA = 0.0;
	double TimeMarkerB = 0.0;

	// Sample Count, Min, Max, Average
	double StatsStartTime = 0.0;
	double StatsEndTime = 0.0;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::MemoryProfiler
