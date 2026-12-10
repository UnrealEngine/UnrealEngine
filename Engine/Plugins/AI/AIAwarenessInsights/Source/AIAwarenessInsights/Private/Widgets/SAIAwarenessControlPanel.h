// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Widgets/AIAwarenessPanelRows.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FAIAwarenessSpatialPlotViewExtender;
class FAIAwarenessTimeline;
class SVerticalBox;

namespace TraceServices
{
	class IAnalysisSession;
}

/**
 * Control panel of the AI Awareness Spatial layer, in three clearly separated parts:
 * - Actions: shortcut buttons.
 * - Filters: controls deciding what the map, the timing tracks and the lists show.
 * - Diagnostics: read-only results; a summary, then a list of NPCs or groups and the selected one's events.
 */
class SAIAwarenessControlPanel : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAIAwarenessControlPanel) {}
	SLATE_END_ARGS()

	/** The extender owns the panel's settings and outlives it (both belong to the module). */
	void Construct(const FArguments& InArgs, FAIAwarenessSpatialPlotViewExtender& InExtender);

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	/** What the Diagnostics list shows. */
	enum class EBrowseMode : uint8
	{
		NPCs,
		Groups
	};

	TSharedRef<SWidget> MakeActionsSection();
	TSharedRef<SWidget> MakeFiltersSection();
	TSharedRef<SWidget> MakeDiagnosticsSection();

	/** Updates every part from the timeline (nullptr without a session) under the caller's read scope. */
	void Refresh(const FAIAwarenessTimeline* Timeline, bool bCheckTimeline);
	void RebuildFilters(const FAIAwarenessTimeline* Timeline);
	void RebuildSummary(const FAIAwarenessTimeline* Timeline);
	void RebuildListRows(const FAIAwarenessTimeline* Timeline);
	/** Rebuilds the details list for the selected NPC or group, depending on the browse mode, and the pane headers. */
	void RebuildEventRows(const FAIAwarenessTimeline* Timeline);
	void UpdateHeaderTexts();
	/**
	 * Selects the shared selection's row; bShowRow means a new selection (not a list rebuild): switch to NPCs and scroll to it.
	 * Returns false when the list has no row for it.
	 */
	bool FollowSharedSelection(bool bShowRow);
	void SetBrowseMode(EBrowseMode InMode);

	/** Adds a category's visibility checkbox, and under it the category's own options, enabled while the category is visible. */
	void AddCategoryFilter(const FString& Category, const FText& Label, const FText& ToolTip, const TSharedRef<SWidget>& Options);
	TSharedRef<SWidget> MakeCategoryOptions(const FString& Category, const TArray<FString>& NoiseTags, const TSet<FString>& CategoriesWithLostStimuli);
	TSharedRef<SWidget> MakeSharingOptions();

	/** Used for both lists: NPC and group rows have the same shape. */
	TSharedRef<ITableRow> GenerateListRow(TSharedPtr<FAIAwarenessListRow> InRow, const TSharedRef<STableViewBase>& OwnerTable);
	TSharedRef<ITableRow> GenerateEventRow(TSharedPtr<FAIAwarenessEventRow> InRow, const TSharedRef<STableViewBase>& OwnerTable);
	void OnAgentSelectionChanged(TSharedPtr<FAIAwarenessListRow> InRow, ESelectInfo::Type SelectInfo);
	void OnGroupSelectionChanged(TSharedPtr<FAIAwarenessListRow> InRow, ESelectInfo::Type SelectInfo);
	void OnEventClicked(TSharedPtr<FAIAwarenessEventRow> InRow);
	FText GetListHeaderText() const { return ListHeaderText; }
	FText GetDetailsHeaderText() const { return DetailsHeaderText; }

	FAIAwarenessSpatialPlotViewExtender* Extender = nullptr;
	EBrowseMode BrowseMode = EBrowseMode::NPCs;
	/** Groups are selected only in this panel; the shared selection (and the map's white ring) is for NPCs. */
	uint64 SelectedGroupId = 0;

	const TraceServices::IAnalysisSession* CachedSession = nullptr;
	uint32 LastTimelineSerial = MAX_uint32;
	uint32 LastFilterSerial = MAX_uint32;
	uint32 LastSelectionSerial = MAX_uint32;
	/** A new map selection whose NPC row was not listed yet; the next list rebuild shows it. */
	bool bShowSelectionWhenListed = false;
	double NextTimelineCheckTime = 0.0;
	/** Set by the list and browse mode callbacks, which have no read scope; the next Tick rebuilds the details. */
	bool bEventRowsDirty = true;

	bool bHasFirstAwarenessEvent = false;
	FText ListHeaderText;
	FText DetailsHeaderText;

	TSharedPtr<SVerticalBox> FiltersBox;
	/** Which sources, categories and tags the filter widgets were built for; unset when they are not built. */
	TOptional<FString> FiltersSignature;
	TSharedPtr<SVerticalBox> SummaryBox;

	TArray<TSharedPtr<FAIAwarenessListRow>> AgentRows;
	TSharedPtr<SListView<TSharedPtr<FAIAwarenessListRow>>> AgentList;
	TArray<TSharedPtr<FAIAwarenessListRow>> GroupRows;
	TSharedPtr<SListView<TSharedPtr<FAIAwarenessListRow>>> GroupList;
	TArray<TSharedPtr<FAIAwarenessEventRow>> EventRows;
	TSharedPtr<SListView<TSharedPtr<FAIAwarenessEventRow>>> EventList;
};
