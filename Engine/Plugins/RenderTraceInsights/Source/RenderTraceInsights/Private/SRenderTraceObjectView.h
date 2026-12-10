// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "RenderTraceObjectViewModel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

namespace TraceServices { class IAnalysisSession; }

class SHeaderRow;
class SMultiLineEditableTextBox;
class SSearchBox;
class SVerticalBox;
class SWidgetSwitcher;
class SWrapBox;

namespace UE
{
namespace RenderTraceInsights
{

// One row in any of the lists: the object list, the event list and the tables.
struct FRenderTraceListItem
{
	int32 SourceIndex = INDEX_NONE;
	TArray<FString> Cells;
};

using FRenderTraceListItemPtr = TSharedPtr<FRenderTraceListItem>;

struct FRenderTraceColumn
{
	FString Label;

	// Fixed width in slate units, or zero to fill the remaining space.
	float Width = 0.0f;

	// Table columns only: whether the table's filter matches against this column's cells.
	bool bSearchable = false;
};

struct FRenderTraceTableDesc
{
	FString Title;
	TArray<FRenderTraceColumn> Columns;
};

// Everything the view implementations need while reading the provider. Only valid inside ReadObjectRows / ReadObjectDetails.
struct FRenderTraceReadContext
{
	const IRenderTraceProvider& Provider;
	const TraceServices::IAnalysisSession& Session;

	FString GetThreadName(uint32 ThreadID) const;
};

DECLARE_DELEGATE_OneParam(FOnRenderTraceNavigate, const FRenderTraceLink& /*Link*/);

// Base view for objects with a lifetime: a filterable list of instances, and for the selected instance a summary, an event list with
// details and callstacks, and extra tables. Derived views only read the provider and fill in generic rows, the base does the display.
class SRenderTraceObjectView : public SCompoundWidget
{
public:
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	// Selects the given instance, clearing the filters if they hide it. Records the selection in the navigation history.
	void SelectObject(uint32 ID);

protected:
	void ConstructView(const FOnRenderTraceNavigate& InOnNavigate);

	virtual ERenderTraceObjectKind GetObjectKind() const = 0;
	virtual FString GetObjectTypeName() const = 0;
	virtual TArray<FRenderTraceColumn> GetListColumns() const = 0;
	virtual TArray<FRenderTraceEventType> GetEventTypes() const = 0;
	virtual TArray<FRenderTraceTableDesc> GetTables() const = 0;

	// Objects without an address (e.g. material updates) put their ID in FRenderTraceObjectRow::Address, which is then filtered and
	// displayed in decimal.
	virtual bool HasAddresses() const
	{
		return true;
	}

	// These run under the analysis session and provider read locks. They must copy everything they need, never keep references.
	virtual void ReadObjectRows(const FRenderTraceReadContext& Context, TArray<FRenderTraceObjectRow>& OutRows) const = 0;
	virtual void ReadObjectDetails(const FRenderTraceReadContext& Context, uint32 ID, FRenderTraceObjectDetails& OutDetails) const = 0;

private:
	TSharedRef<SWidget> ConstructToolbar();
	TSharedRef<SWidget> ConstructObjectList();
	TSharedRef<SWidget> ConstructSummary();
	TSharedRef<SWidget> ConstructPages();
	TSharedRef<SWidget> ConstructEventsPage();
	TSharedRef<SWidget> ConstructTablePage(int32 TableIndex);
	TSharedRef<SHeaderRow> ConstructHeaderRow(TConstArrayView<FRenderTraceColumn> Columns) const;
	TSharedRef<SWidget> ConstructFields(TConstArrayView<FRenderTraceField> Fields);

	TSharedPtr<const TraceServices::IAnalysisSession> GetAnalysisSession() const;
	void Refresh(bool bForce);
	void RefreshDetails();
	void ApplyObjectFilters();
	void ApplyEventFilters();
	void RefreshSummaryWidgets();
	void RefreshSelectedEvent();
	void RefreshCallstack();
	void SetSelectedObject(uint32 ID, bool bRecordHistory);
	void SelectEvent(uint32 EventID);
	void ApplyTableFilter(int32 TableIndex);
	void RefreshTableDetails(int32 TableIndex);
	bool IsTableVisible(int32 TableIndex) const;
	TArray<FRenderTraceField> GetSelectedTableRowFields(int32 TableIndex) const;

	void OnObjectSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo);
	void OnEventSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo);
	void OnTableSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo, int32 TableIndex);
	void OnAddressFilterChanged(const FText& Text);
	void OnNameFilterChanged(const FText& Text);
	void FollowLink(const FRenderTraceLink& Link);
	void NavigateHistory(int32 Delta);
	TSharedRef<ITableRow> GenerateRow(FRenderTraceListItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable) const;

	FString GetSelectionHeading() const;
	FString GetSummaryText() const;
	FString GetEventsText() const;
	FString GetSelectedEventText() const;
	FString GetTableText(int32 TableIndex) const;
	FString GetSelectedTableRowText(int32 TableIndex) const;
	static FString FieldsToText(TConstArrayView<FRenderTraceField> Fields, const FString& Indent);
	void CopyToClipboard(const FString& Text) const;

	FOnRenderTraceNavigate OnNavigate;

	// Cached so the views can be constructed once and reused.
	TArray<FRenderTraceColumn> ListColumns;
	TArray<FRenderTraceEventType> EventTypes;
	TArray<FRenderTraceTableDesc> TableDescs;

	// Snapshot of the provider data.
	TWeakPtr<const TraceServices::IAnalysisSession> CachedSession;
	uint64 CachedModCount = ~0ull;
	double NextRefreshTime = 0.0;
	TArray<FRenderTraceObjectRow> ObjectRows;
	FRenderTraceObjectDetails Details;

	// List contents after filtering.
	TArray<FRenderTraceListItemPtr> ObjectItems;
	TArray<FRenderTraceListItemPtr> EventItems;
	TArray<TArray<FRenderTraceListItemPtr>> TableItems;

	// Selected row of each table, as an index into the table's rows. Kept by index because the rows are rebuilt on every refresh.
	TArray<int32> SelectedTableRows;

	FString AddressFilter;
	FString NameFilter;
	TSet<FName> VisibleEventTypes;

	// One filter per table, kept when another object is selected.
	TArray<FString> TableFilters;

	uint32 SelectedObjectID = INVALID_EVENT_ID;
	uint32 SelectedEventID = INVALID_EVENT_ID;
	int32 SelectedEventIndex = INDEX_NONE;
	uint32 DisplayedCallstackID = 0;
	bool bCallstackPending = false;

	TArray<uint32> History;
	int32 HistoryIndex = INDEX_NONE;

	TSharedPtr<SSearchBox> AddressFilterBox;
	TSharedPtr<SSearchBox> NameFilterBox;
	TSharedPtr<SListView<FRenderTraceListItemPtr>> ObjectList;
	TSharedPtr<SVerticalBox> SummaryBox;
	TSharedPtr<SWidgetSwitcher> PageSwitcher;
	TSharedPtr<SWrapBox> EventFilterBox;
	TSharedPtr<SListView<FRenderTraceListItemPtr>> EventList;
	TSharedPtr<SVerticalBox> EventDetailsBox;
	TSharedPtr<SMultiLineEditableTextBox> CallstackText;
	TArray<TSharedPtr<SListView<FRenderTraceListItemPtr>>> TableLists;
	TArray<TSharedPtr<SVerticalBox>> TableDetailsBoxes;
};

} //namespace RenderTraceInsights
} //namespace UE
