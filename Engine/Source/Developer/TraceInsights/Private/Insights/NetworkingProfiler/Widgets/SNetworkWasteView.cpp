// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNetworkWasteView.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "SlateOptMacros.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Views/SExpanderArrow.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableViewBase.h"
#include "Widgets/Views/SHeaderRow.h"

#include "TraceServices/AnalysisService.h"
#include "TraceServices/Containers/Tables.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/NetProfiler.h"

#include "InsightsCore/Common/Stopwatch.h"
#include "InsightsCore/Table/ViewModels/Table.h"
#include "InsightsCore/Table/ViewModels/TableColumn.h"
#include "InsightsCore/Table/ViewModels/TableCellValueFormatter.h"
#include "InsightsCore/Table/ViewModels/TableCellValueSorter.h"

#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/NetworkingProfiler/ViewModels/NetReplicationStats.h"
#include "Insights/NetworkingProfiler/ViewModels/NetWasteViewColumnFactory.h"
#include "Insights/NetworkingProfiler/Widgets/SNetworkingProfilerWindow.h"

#define LOCTEXT_NAMESPACE "UE::Insights::NetworkingProfiler::SNetworkWasteView"

namespace UE::Insights::NetworkingProfiler
{

namespace NetWaste_Private
{
	FString GetPropertyClassName(const FString& StateName)
	{
		for (const TCHAR* Suffix : { IrisReplicationStateSuffix::State, IrisReplicationStateSuffix::InitOnly, IrisReplicationStateSuffix::LifetimeConditionals, IrisReplicationStateSuffix::Functions })
		{
			if (StateName.EndsWith(Suffix, ESearchCase::CaseSensitive))
			{
				return StateName.LeftChop(FCString::Strlen(Suffix));
			}
		}
		return StateName;
	}

	TArray<TSharedPtr<FNetWastePropertyItem>> BuildPropertyTree(TConstArrayView<FNetWastePropertyItem> Samples)
	{
		TArray<TSharedPtr<FNetWastePropertyItem>> Roots;
		TMap<FString, TSharedPtr<FNetWastePropertyItem>> Classes;
		TMap<TPair<FString, FString>, TSharedPtr<FNetWastePropertyItem>> Properties;
		for (const FNetWastePropertyItem& Sample : Samples)
		{
			TSharedPtr<FNetWastePropertyItem>& Class = Classes.FindOrAdd(Sample.ClassName);
			if (!Class)
			{
				Class = MakeShared<FNetWastePropertyItem>();
				Class->Name = Sample.ClassName;
				Roots.Add(Class);
			}
			TSharedPtr<FNetWastePropertyItem>& Property = Properties.FindOrAdd({ Sample.ClassName, Sample.Name });
			if (!Property)
			{
				Property = MakeShared<FNetWastePropertyItem>();
				Property->Name = Sample.Name;
				Property->ClassName = Sample.ClassName;
				Class->Children.Add(Property);
			}
			Class->PollCount += Sample.PollCount;
			Property->PollCount += Sample.PollCount;
		}
		return Roots;
	}

	class SNetWasteTableRow : public SMultiColumnTableRow<FNetWasteNodePtr>
	{
	public:
		SLATE_BEGIN_ARGS(SNetWasteTableRow) {}
			SLATE_ARGUMENT(TSharedPtr<FTable>, Table)
			SLATE_ARGUMENT(FNetWasteNodePtr, NodePtr)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView)
		{
			Table = InArgs._Table;
			NodePtr = InArgs._NodePtr;
			SMultiColumnTableRow<FNetWasteNodePtr>::Construct(SMultiColumnTableRow<FNetWasteNodePtr>::FArguments(), InOwnerTableView);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
		{
			if (!Table.IsValid() || !NodePtr.IsValid())
			{
				return SNullWidget::NullWidget;
			}
			TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnName);
			if (!ColumnPtr.IsValid())
			{
				return SNullWidget::NullWidget;
			}
			const FTableColumn& Column = *ColumnPtr;

			FText CellText;
			if (TSharedPtr<ITableCellValueFormatter> Formatter = Column.GetValueFormatter())
			{
				CellText = Formatter->FormatValue(Column, *NodePtr);
			}
			else
			{
				CellText = NodePtr->GetDisplayName();
			}

			// Show a hot-path warning icon in the Name column when poll waste is high:
			// most objects of this class are being dirty-checked every frame without any state to replicate.
			if (ColumnName == FNetWasteViewColumns::NameColumnID)
			{
				const auto& Stats = NodePtr->GetAggregatedStats();
				const bool bHighPollWaste = Stats.PollCount > 0 &&
					Stats.PollWasteCount > Stats.PollCount * 4 / 5; // > 80%

				if (bHighPollWaste)
				{
					return SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(0.0f, 0.0f, 3.0f, 0.0f)
						[
							SNew(SImage)
							.Image(FInsightsStyle::GetBrush("Icons.HotPath.TreeItem"))
							.ColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.25f, 0.1f, 1.0f)))
							.ToolTipText(LOCTEXT("PollWasteWarning_Tooltip",
								"Poll Waste > 80% — most dirty checks for this class found nothing to replicate, wasted CPU. "
								"Select this row to see per-property poll counts (needs net.Iris.Stats.RecordPropertyPollStats). "
								"Enable net.Iris.Poll.EnableVerboseProfiling to see per-property poll time in Timing Insights."))
						]
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(CellText)
						];
				}
			}

			return SNew(SBox)
				.Padding(FMargin(4.0f, 0.0f))
				.HAlign(Column.GetHorizontalAlignment())
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(CellText)
				];
		}

	private:
		TSharedPtr<FTable> Table;
		FNetWasteNodePtr NodePtr;
	};

	class SNetWastePropertyRow : public SMultiColumnTableRow<TSharedPtr<FNetWastePropertyItem>>
	{
	public:
		SLATE_BEGIN_ARGS(SNetWastePropertyRow) {}
			SLATE_ARGUMENT(TSharedPtr<FNetWastePropertyItem>, Item)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& OwnerTable)
		{
			Item = InArgs._Item;
			SMultiColumnTableRow<TSharedPtr<FNetWastePropertyItem>>::Construct(FSuperRowType::FArguments(), OwnerTable);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnId) override
		{
			if (!Item)
			{
				return SNullWidget::NullWidget;
			}
			const FText QualifiedName = FText::FromString(Item->ClassName.IsEmpty() ? Item->Name : Item->ClassName + TEXT(".") + Item->Name);
			const FText Text = ColumnId == TEXT("Property") ? FText::FromString(Item->Name) : FText::AsNumber(Item->PollCount);
			TSharedRef<SWidget> Cell = SNew(STextBlock).Text(Text).ToolTipText(QualifiedName);
			if (ColumnId == TEXT("Property"))
			{
				Cell = SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SExpanderArrow, SharedThis(this))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
					[
						Cell
					];
			}
			return SNew(SBox)
				.Padding(FMargin(4.0f, 0.0f))
				.HAlign(ColumnId == TEXT("Property") ? HAlign_Left : HAlign_Right)
				.VAlign(VAlign_Center)
				[
					Cell
				];
		}

	private:
		TSharedPtr<FNetWastePropertyItem> Item;
	};
} // namespace NetWaste_Private

SNetworkWasteView::SNetworkWasteView()
	: Table(MakeShared<FTable>())
	, ColumnBeingSorted(FNetWasteViewColumns::BandwidthWastePctColumnID)
	, ColumnSortMode(EColumnSortMode::Descending)
{
}

SNetworkWasteView::~SNetworkWasteView()
{
	if (FInsightsManager::Get().IsValid())
	{
		FInsightsManager::Get()->GetSessionChangedEvent().RemoveAll(this);
	}
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SNetworkWasteView::Construct(const FArguments& InArgs, TWeakPtr<SNetworkingProfilerWindow> InProfilerWindow)
{
	ProfilerWindowWeakPtr = InProfilerWindow;

	SAssignNew(ExternalScrollbar, SScrollBar).AlwaysShowScrollbar(true);

	TSharedRef<SHeaderRow> PropertyHeader = SNew(SHeaderRow);
	const auto AddPropertyColumn = [this, &PropertyHeader](FName Id, const FText& Label, const FText& Tooltip, float Width)
	{
		PropertyHeader->AddColumn(SHeaderRow::Column(Id).DefaultLabel(Label).DefaultTooltip(Tooltip).FillWidth(Width)
			.SortMode(this, &SNetworkWasteView::GetPropertySortMode, Id).OnSort(this, &SNetworkWasteView::OnPropertySortChanged));
	};
	AddPropertyColumn(TEXT("Property"), LOCTEXT("PropertyHeader_Property", "Class / property"),
		LOCTEXT("PropertyTooltip_Property", "Expand a class to see its properties. Matching class and property names are aggregated across recorded states and instances."), 0.8f);
	AddPropertyColumn(TEXT("Polls"), LOCTEXT("PropertyHeader_Polls", "Polls"),
		LOCTEXT("PropertyTooltip_Polls", "Number of times the property was polled. Fast arrays and custom fragments are not included."), 0.2f);

	ChildSlot
	[
		SNew(SVerticalBox)

		// Search box
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SAssignNew(SearchBox, SSearchBox)
			.HintText(LOCTEXT("SearchBoxHint", "Search by class/type name"))
			.ToolTipText(LOCTEXT("SearchBoxTooltip", "Filter the rows below by class/type name."))
			.OnTextChanged(this, &SNetworkWasteView::SearchBox_OnTextChanged)
			.IsEnabled(this, &SNetworkWasteView::SearchBox_IsEnabled)
		]

		// Empty-state hint shown when no rows are present
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.0f, 4.0f)
		[
			SNew(STextBlock)
			.Text(this, &SNetworkWasteView::GetEmptyHintText)
			.Visibility(this, &SNetworkWasteView::GetEmptyHintVisibility)
			.AutoWrapText(true)
		]

		// List view
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		.Padding(0.0f, 2.0f, 0.0f, 0.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			+ SSplitter::Slot().Value(0.6f)
			[
				SNew(SHorizontalBox)

				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				[
					SAssignNew(ListView, SListView<FNetWasteNodePtr>)
					.ExternalScrollbar(ExternalScrollbar)
					.SelectionMode(ESelectionMode::Single)
					.ListItemsSource(&FilteredItems)
					.OnGenerateRow(this, &SNetworkWasteView::ListView_OnGenerateRow)
					.OnSelectionChanged(this, &SNetworkWasteView::ListView_OnSelectionChanged)
					.HeaderRow
					(
						SAssignNew(ListHeaderRow, SHeaderRow)
						.Visibility(EVisibility::Visible)
					)
				]

				+ SHorizontalBox::Slot()
				.AutoWidth()
				[
					SNew(SBox)
					.WidthOverride(FOptionalSize(13.0f))
					[
						ExternalScrollbar.ToSharedRef()
					]
				]
			]
			+ SSplitter::Slot().Value(0.4f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(8.0f, 4.0f)
				[
					SNew(STextBlock).Text(this, &SNetworkWasteView::GetPropertyTitle)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(8.0f, 2.0f)
				[
					SNew(STextBlock).Text(this, &SNetworkWasteView::GetPropertyHint).AutoWrapText(true)
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)
				[
					SAssignNew(PropertyTree, STreeView<TSharedPtr<FNetWastePropertyItem>>)
					.TreeItemsSource(&PropertyItems)
					.SelectionMode(ESelectionMode::Single)
					.OnGenerateRow(this, &SNetworkWasteView::PropertyTree_OnGenerateRow)
					.OnGetChildren(this, &SNetworkWasteView::PropertyTree_OnGetChildren)
					.HeaderRow(PropertyHeader)
				]
			]
		]
	];

	InitializeAndShowHeaderColumns();

	TextFilter = MakeShared<FNetWasteNodeTextFilter>(FNetWasteNodeTextFilter::FItemToStringArray::CreateSP(this, &SNetworkWasteView::HandleItemToStringArray));
	Filters = MakeShared<FNetWasteNodeFilterCollection>();
	Filters->Add(TextFilter);

	CreateSortings();
	UpdateCurrentSortingByColumn();

	FInsightsManager::Get()->GetSessionChangedEvent().AddSP(this, &SNetworkWasteView::InsightsManager_OnSessionChanged);
	InsightsManager_OnSessionChanged();
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void SNetworkWasteView::InsightsManager_OnSessionChanged()
{
	TSharedPtr<const TraceServices::IAnalysisSession> NewSession = FInsightsManager::Get()->GetSession();
	if (NewSession != Session)
	{
		Session = NewSession;
		Reset();
	}
}

void SNetworkWasteView::Reset()
{
	ResetStats();
}

void SNetworkWasteView::ResetStats()
{
	AllItems.Reset();
	FilteredItems.Reset();
	PropertyPacketRanges.Reset();
	SelectedTypeNameIndex.Reset();
	SelectedTypeName = FText::GetEmpty();
	bStatsValid = false;
	if (ListView)
	{
		ListView->ClearSelection();
	}
	RefreshPropertyStats();
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SNetworkWasteView::UpdateStats(uint32 InGameInstanceIndex, uint32 InConnectionIndex, TraceServices::ENetProfilerConnectionMode InConnectionMode, uint32 InPacketStartIndex, uint32 InPacketEndIndex)
{
	GameInstanceIndex = InGameInstanceIndex;
	ConnectionIndex = InConnectionIndex;
	ConnectionMode = InConnectionMode;
	PacketStartIndex = InPacketStartIndex;
	PacketEndIndex = InPacketEndIndex;

	AllItems.Reset();
	FilteredItems.Reset();
	PropertyPacketRanges.Reset();
	bPropertyStatsDirty = true;

	auto MarkInvalidAndRefresh = [this]()
	{
		bStatsValid = false;
		RefreshPropertyStats();
		if (ListView.IsValid())
		{
			ListView->RequestListRefresh();
		}
	};

	// Network Waste panel only works for Outgoing packets.
	if (InConnectionMode == TraceServices::ENetProfilerConnectionMode::Incoming)
	{
		MarkInvalidAndRefresh();
		return;
	}

	if (!Session.IsValid() || InPacketEndIndex == 0 || InPacketStartIndex >= InPacketEndIndex)
	{
		MarkInvalidAndRefresh();
		return;
	}

	const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session.Get());
	if (Provider == nullptr)
	{
		MarkInvalidAndRefresh();
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

	const uint32 InclusiveEnd = (InPacketEndIndex > 0) ? (InPacketEndIndex - 1u) : 0u;
	PropertyPacketRanges.Add({ InConnectionIndex, InPacketStartIndex, InclusiveEnd });
	TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedTypeStats>> AggTable(
		Provider->CreateTypeStatsAggregation(InConnectionIndex, InConnectionMode, InPacketStartIndex, InclusiveEnd));
	if (!AggTable.IsValid())
	{
		MarkInvalidAndRefresh();
		return;
	}

	for (auto Reader(AggTable->CreateReader()); Reader->IsValid(); Reader->NextRow())
	{
		const TraceServices::FNetProfilerAggregatedTypeStats* Row = Reader->GetCurrentRow();
		if (!Row)
		{
			continue;
		}

		FText DisplayName;
		Provider->ReadName(Row->TypeNameIndex,
			[&DisplayName](const TraceServices::FNetProfilerName& InName)
			{
				DisplayName = FText::FromString(InName.Name);
			});
		if (DisplayName.IsEmpty())
		{
			DisplayName = FText::FromString(FString::Printf(TEXT("Type_%u"), Row->TypeNameIndex));
		}

		FNetWasteNodePtr Node = MakeShared<FNetWasteNode>(Row->TypeNameIndex, DisplayName, *Row);
		AllItems.Add(Node);
	}

	bStatsValid = true;
	SortNodes();
	ApplyFiltering();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SNetworkWasteView::UpdateStats(uint32 InGameInstanceIndex, const TArray<TraceServices::FNetProfilerPacketRange>& InPacketRanges, TraceServices::ENetProfilerConnectionMode InConnectionMode)
{
	AllItems.Reset();
	FilteredItems.Reset();
	PropertyPacketRanges.Reset();
	bPropertyStatsDirty = true;
	ConnectionMode = InConnectionMode;
	if (InConnectionMode == TraceServices::ENetProfilerConnectionMode::Incoming || !Session.IsValid() ||
		InPacketRanges.IsEmpty())
	{
		ResetStats();
		return;
	}

	const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session.Get());
	if (Provider == nullptr)
	{
		ResetStats();
		return;
	}

	TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

	for (const TraceServices::FNetProfilerPacketRange& Range : InPacketRanges)
	{
		const uint32 PacketCount = Provider->GetPacketCount(Range.ConnectionIndex, InConnectionMode);
		if (PacketCount == 0 || Range.PacketStartIndex >= PacketCount || Range.PacketStartIndex > Range.PacketEndIndex)
		{
			continue;
		}
		PropertyPacketRanges.Add({ Range.ConnectionIndex, Range.PacketStartIndex, FMath::Min(Range.PacketEndIndex, PacketCount - 1) });
	}

	TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedTypeStats>> AggregationTable(Provider->CreateTypeStatsAggregation(PropertyPacketRanges, InConnectionMode));
	if (AggregationTable.IsValid())
	{
		for (TUniquePtr<TraceServices::ITableReader<TraceServices::FNetProfilerAggregatedTypeStats>> Reader(AggregationTable->CreateReader()); Reader->IsValid(); Reader->NextRow())
		{
			const TraceServices::FNetProfilerAggregatedTypeStats& Row = *Reader->GetCurrentRow();
			FText DisplayName;
			Provider->ReadName(Row.TypeNameIndex, [&DisplayName](const TraceServices::FNetProfilerName& InName) { DisplayName = FText::FromString(InName.Name); });
			if (DisplayName.IsEmpty())
			{
				DisplayName = FText::FromString(FString::Printf(TEXT("Type_%u"), Row.TypeNameIndex));
			}
			AllItems.Add(MakeShared<FNetWasteNode>(Row.TypeNameIndex, DisplayName, Row));
		}
	}
	bStatsValid = true;
	SortNodes();
	ApplyFiltering();
}

TSharedRef<ITableRow> SNetworkWasteView::ListView_OnGenerateRow(FNetWasteNodePtr Node, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(NetWaste_Private::SNetWasteTableRow, OwnerTable)
		.Table(Table)
		.NodePtr(Node);
}

void SNetworkWasteView::ListView_OnSelectionChanged(FNetWasteNodePtr SelectedItem, ESelectInfo::Type SelectInfo)
{
	SelectedTypeNameIndex.Reset();
	SelectedTypeName = FText::GetEmpty();
	if (SelectedItem)
	{
		SelectedTypeNameIndex = SelectedItem->GetTypeNameIndex();
		SelectedTypeName = SelectedItem->GetDisplayName();
	}
	if (SelectInfo != ESelectInfo::Direct)
	{
		RefreshPropertyStats();
	}
}

void SNetworkWasteView::RefreshPropertyStats()
{
	bPropertyStatsDirty = false;
	const bool bFirstPopulation = PropertyItems.IsEmpty();
	TSet<FString> ExpandedClasses;
	if (PropertyTree)
	{
		for (const TSharedPtr<FNetWastePropertyItem>& Class : PropertyItems)
		{
			if (PropertyTree->IsItemExpanded(Class))
			{
				ExpandedClasses.Add(Class->Name);
			}
		}
		PropertyTree->ClearExpandedItems();
	}
	PropertyItems.Reset();
	if (bStatsValid && Session && SelectedTypeNameIndex.IsSet())
	{
		if (const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(*Session))
		{
			TraceServices::FAnalysisSessionReadScope ReadScope(*Session);
			TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedPropertyStats>> Stats(Provider->CreatePropertyStatsAggregation(PropertyPacketRanges, ConnectionMode, SelectedTypeNameIndex.GetValue()));
			TArray<FNetWastePropertyItem> Samples;
			TUniquePtr<TraceServices::ITableReader<TraceServices::FNetProfilerAggregatedPropertyStats>> Reader(Stats.IsValid() ? Stats->CreateReader() : nullptr);
			for (; Reader.IsValid() && Reader->IsValid(); Reader->NextRow())
			{
				const TraceServices::FNetProfilerAggregatedPropertyStats& Row = *Reader->GetCurrentRow();
				FNetWastePropertyItem& Sample = Samples.AddDefaulted_GetRef();
				static_cast<TraceServices::FNetProfilerAggregatedPropertyStats&>(Sample) = Row;
				FString StateName;
				Provider->ReadName(Row.StateNameIndex, [&StateName](const TraceServices::FNetProfilerName& Name) { StateName = Name.Name; });
				Provider->ReadName(Row.PropertyNameIndex, [&Sample](const TraceServices::FNetProfilerName& Name) { Sample.Name = Name.Name; });
				Sample.ClassName = NetWaste_Private::GetPropertyClassName(StateName);
			}
			PropertyItems = NetWaste_Private::BuildPropertyTree(Samples);
		}
	}
	SortPropertyItems();
	if (PropertyTree)
	{
		for (const TSharedPtr<FNetWastePropertyItem>& Class : PropertyItems)
		{
			PropertyTree->SetItemExpansion(Class, ExpandedClasses.Contains(Class->Name) || (bFirstPopulation && Class == PropertyItems[0]));
		}
	}
}

TSharedRef<ITableRow> SNetworkWasteView::PropertyTree_OnGenerateRow(TSharedPtr<FNetWastePropertyItem> Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(NetWaste_Private::SNetWastePropertyRow, OwnerTable).Item(Item);
}

void SNetworkWasteView::PropertyTree_OnGetChildren(TSharedPtr<FNetWastePropertyItem> Item, TArray<TSharedPtr<FNetWastePropertyItem>>& OutChildren) const
{
	if (Item)
	{
		OutChildren.Append(Item->Children);
	}
}

EColumnSortMode::Type SNetworkWasteView::GetPropertySortMode(FName ColumnId) const
{
	return PropertySortColumn == ColumnId ? PropertySortMode : EColumnSortMode::None;
}

void SNetworkWasteView::OnPropertySortChanged(EColumnSortPriority::Type Priority, const FName& ColumnId, EColumnSortMode::Type SortMode)
{
	PropertySortColumn = ColumnId;
	PropertySortMode = SortMode;
	SortPropertyItems();
}

void SNetworkWasteView::SortPropertyItems()
{
	const auto CompareItems = [this](const TSharedPtr<FNetWastePropertyItem>& Left, const TSharedPtr<FNetWastePropertyItem>& Right)
	{
		const FNetWastePropertyItem& A = PropertySortMode == EColumnSortMode::Ascending ? *Left : *Right;
		const FNetWastePropertyItem& B = PropertySortMode == EColumnSortMode::Ascending ? *Right : *Left;
		if (PropertySortColumn == TEXT("Polls") && A.PollCount != B.PollCount)
		{
			return A.PollCount < B.PollCount;
		}
		return A.Name < B.Name;
	};
	PropertyItems.Sort(CompareItems);
	for (const TSharedPtr<FNetWastePropertyItem>& Class : PropertyItems)
	{
		Class->Children.Sort(CompareItems);
	}
	if (PropertyTree)
	{
		PropertyTree->RequestTreeRefresh();
	}
}

FText SNetworkWasteView::GetPropertyTitle() const
{
	return SelectedTypeNameIndex.IsSet() ? FText::Format(LOCTEXT("PropertyTitleSelected", "Property polling - {0}"), SelectedTypeName) : LOCTEXT("PropertyTitle", "Property polling");
}

FText SNetworkWasteView::GetPropertyHint() const
{
	if (!SelectedTypeNameIndex.IsSet())
	{
		return LOCTEXT("SelectPropertyType", "Select a class/type above to inspect its per-property poll counts.");
	}
	if (PropertyItems.IsEmpty())
	{
		return LOCTEXT("NoPropertyData", "No property polls were recorded for this selection. Enable net.Iris.Stats.RecordPropertyPollStats 1 in the game server and record a new NetTrace capture.");
	}
	return LOCTEXT("PropertyCostMeaning", "Expand a class to see aggregated properties.");
}

void SNetworkWasteView::InitializeAndShowHeaderColumns()
{
	TArray<TSharedRef<FTableColumn>> Columns;
	FNetWasteViewColumnFactory::CreateNetWasteViewColumns(Columns);
	Table->SetColumns(Columns);

	for (const TSharedRef<FTableColumn>& ColumnRef : Table->GetColumns())
	{
		if (ColumnRef->ShouldBeVisible())
		{
			ShowColumn(ColumnRef->GetId());
		}
	}
}

FText SNetworkWasteView::GetColumnHeaderText(const FName ColumnId) const
{
	const FTableColumn& Column = *Table->FindColumnChecked(ColumnId);
	return Column.GetShortName();
}

TSharedRef<SWidget> SNetworkWasteView::TreeViewHeaderRow_GenerateColumnMenu(const FTableColumn& Column)
{
	bool bIsMenuVisible = false;
	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, NULL);

	if (Column.CanBeHidden())
	{
		MenuBuilder.BeginSection("Column", LOCTEXT("HeaderRow_Header_Column", "Column"));
		FUIAction Action_HideColumn(
			FExecuteAction::CreateSP(this, &SNetworkWasteView::HideColumn, Column.GetId()),
			FCanExecuteAction::CreateSP(this, &SNetworkWasteView::CanHideColumn, Column.GetId()));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("HeaderRow_HideColumn", "Hide"),
			LOCTEXT("HeaderRow_HideColumn_Desc", "Hides the selected column"),
			FSlateIcon(), Action_HideColumn, NAME_None, EUserInterfaceActionType::Button);
		bIsMenuVisible = true;
		MenuBuilder.EndSection();
	}

	if (Column.CanBeSorted())
	{
		MenuBuilder.BeginSection("SortMode", LOCTEXT("HeaderRow_Header_SortMode", "Sort Mode"));
		FUIAction Action_SortAscending(
			FExecuteAction::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_Execute, Column.GetId(), EColumnSortMode::Ascending),
			FCanExecuteAction::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_CanExecute, Column.GetId(), EColumnSortMode::Ascending),
			FIsActionChecked::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_IsChecked, Column.GetId(), EColumnSortMode::Ascending));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("HeaderRow_SortAscending", "Sort Ascending"),
			LOCTEXT("HeaderRow_SortAscending_Desc", "Sorts ascending"),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.SortUp"),
			Action_SortAscending, NAME_None, EUserInterfaceActionType::RadioButton);

		FUIAction Action_SortDescending(
			FExecuteAction::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_Execute, Column.GetId(), EColumnSortMode::Descending),
			FCanExecuteAction::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_CanExecute, Column.GetId(), EColumnSortMode::Descending),
			FIsActionChecked::CreateSP(this, &SNetworkWasteView::HeaderMenu_SortMode_IsChecked, Column.GetId(), EColumnSortMode::Descending));
		MenuBuilder.AddMenuEntry(
			LOCTEXT("HeaderRow_SortDescending", "Sort Descending"),
			LOCTEXT("HeaderRow_SortDescending_Desc", "Sorts descending"),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "Icons.SortDown"),
			Action_SortDescending, NAME_None, EUserInterfaceActionType::RadioButton);
		bIsMenuVisible = true;
		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection("Columns", LOCTEXT("HeaderRow_Header_Columns", "Column Visibility"));
	for (const TSharedRef<FTableColumn>& ColRef : Table->GetColumns())
	{
		const FTableColumn& Col = *ColRef;
		if (!Col.CanBeHidden())
		{
			continue;
		}
		FUIAction Action_ToggleColumn(
			FExecuteAction::CreateSP(this, &SNetworkWasteView::ToggleColumnVisibility, Col.GetId()),
			FCanExecuteAction::CreateSP(this, &SNetworkWasteView::CanToggleColumnVisibility, Col.GetId()),
			FIsActionChecked::CreateSP(this, &SNetworkWasteView::IsColumnVisible, Col.GetId()));
		MenuBuilder.AddMenuEntry(
			Col.GetTitleName(), Col.GetDescription(),
			FSlateIcon(), Action_ToggleColumn, NAME_None, EUserInterfaceActionType::ToggleButton);
	}

	FUIAction Action_ShowAll(
		FExecuteAction::CreateSP(this, &SNetworkWasteView::ContextMenu_ShowAllColumns_Execute),
		FCanExecuteAction::CreateSP(this, &SNetworkWasteView::ContextMenu_ShowAllColumns_CanExecute));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("HeaderRow_ShowAllColumns", "Show All Columns"),
		LOCTEXT("HeaderRow_ShowAllColumns_Desc", "Shows every column."),
		FSlateIcon(), Action_ShowAll, NAME_None, EUserInterfaceActionType::Button);

	FUIAction Action_Reset(
		FExecuteAction::CreateSP(this, &SNetworkWasteView::ContextMenu_ResetColumns_Execute),
		FCanExecuteAction::CreateSP(this, &SNetworkWasteView::ContextMenu_ResetColumns_CanExecute));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("HeaderRow_ResetColumns", "Reset Columns to Default"),
		LOCTEXT("HeaderRow_ResetColumns_Desc", "Resets column visibility to defaults."),
		FSlateIcon(), Action_Reset, NAME_None, EUserInterfaceActionType::Button);
	bIsMenuVisible = true;
	MenuBuilder.EndSection();

	return bIsMenuVisible ? MenuBuilder.MakeWidget() : (TSharedRef<SWidget>)SNullWidget::NullWidget;
}

void SNetworkWasteView::CreateSortings()
{
	AvailableSorters.Reset();
	for (const TSharedRef<FTableColumn>& ColumnRef : Table->GetColumns())
	{
		if (TSharedPtr<ITableCellValueSorter> Sorter = ColumnRef->GetValueSorter())
		{
			AvailableSorters.Add(Sorter);
		}
	}
}

void SNetworkWasteView::UpdateCurrentSortingByColumn()
{
	CurrentSorter.Reset();
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnBeingSorted);
	if (ColumnPtr.IsValid())
	{
		CurrentSorter = ColumnPtr->GetValueSorter();
	}
}

void SNetworkWasteView::SortNodes()
{
	if (!CurrentSorter.IsValid() || AllItems.Num() <= 1)
	{
		return;
	}

	TArray<FBaseTreeNodePtr> ToSort;
	ToSort.Reserve(AllItems.Num());
	for (const FNetWasteNodePtr& N : AllItems)
	{
		ToSort.Add(N);
	}

	const ESortMode SortMode = (ColumnSortMode == EColumnSortMode::Ascending) ? ESortMode::Ascending : ESortMode::Descending;
	CurrentSorter->Sort(ToSort, SortMode);

	AllItems.Reset();
	AllItems.Reserve(ToSort.Num());
	for (const FBaseTreeNodePtr& B : ToSort)
	{
		AllItems.Add(StaticCastSharedPtr<FNetWasteNode>(B));
	}
}

EColumnSortMode::Type SNetworkWasteView::GetSortModeForColumn(const FName ColumnId) const
{
	if (ColumnId != ColumnBeingSorted)
	{
		return EColumnSortMode::None;
	}
	return ColumnSortMode;
}

void SNetworkWasteView::SetSortModeForColumn(const FName& ColumnId, EColumnSortMode::Type SortMode)
{
	ColumnBeingSorted = ColumnId;
	ColumnSortMode = SortMode;
	UpdateCurrentSortingByColumn();
}

void SNetworkWasteView::OnSortModeChanged(const EColumnSortPriority::Type SortPriority, const FName& ColumnId, const EColumnSortMode::Type SortMode)
{
	SetSortModeForColumn(ColumnId, SortMode);
	SortNodes();
	ApplyFiltering();
}

bool SNetworkWasteView::HeaderMenu_SortMode_IsChecked(const FName ColumnId, const EColumnSortMode::Type InSortMode)
{
	return ColumnBeingSorted == ColumnId && ColumnSortMode == InSortMode;
}

bool SNetworkWasteView::HeaderMenu_SortMode_CanExecute(const FName ColumnId, const EColumnSortMode::Type InSortMode) const
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	return ColumnPtr.IsValid() && ColumnPtr->CanBeSorted();
}

void SNetworkWasteView::HeaderMenu_SortMode_Execute(const FName ColumnId, const EColumnSortMode::Type InSortMode)
{
	SetSortModeForColumn(ColumnId, InSortMode);
	SortNodes();
	ApplyFiltering();
}

bool SNetworkWasteView::CanShowColumn(const FName ColumnId) const
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	return ColumnPtr.IsValid() && !ColumnPtr->IsVisible();
}

void SNetworkWasteView::ShowColumn(const FName ColumnId)
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	if (!ColumnPtr.IsValid() || !ListHeaderRow.IsValid())
	{
		return;
	}
	FTableColumn& Column = *ColumnPtr;
	Column.Show();

	SHeaderRow::FColumn::FArguments ColumnArgs;
	ColumnArgs
		.ColumnId(Column.GetId())
		.DefaultLabel(Column.GetShortName())
		.HAlignHeader(HAlign_Center)
		.VAlignHeader(VAlign_Center)
		.HeaderContentPadding(FMargin(2.0f))
		.HAlignCell(static_cast<EHorizontalAlignment>(Column.GetHorizontalAlignment()))
		.VAlignCell(VAlign_Fill)
		.SortMode(this, &SNetworkWasteView::GetSortModeForColumn, Column.GetId())
		.OnSort(this, &SNetworkWasteView::OnSortModeChanged)
		.FillWidth(Column.GetInitialWidth())
		.HeaderContent()
		[
			SNew(SBox)
			.ToolTipText(Column.GetDescription())
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.0f, 3.0f))
			[
				SNew(STextBlock).Text(Column.GetShortName())
			]
		]
		.MenuContent()
		[
			TreeViewHeaderRow_GenerateColumnMenu(Column)
		];

	int32 InsertIndex = 0;
	for (const TSharedRef<FTableColumn>& Other : Table->GetColumns())
	{
		if (Other->GetId() == ColumnId)
		{
			break;
		}
		if (Other->IsVisible())
		{
			++InsertIndex;
		}
	}

	ListHeaderRow->InsertColumn(ColumnArgs, InsertIndex);
}

bool SNetworkWasteView::CanHideColumn(const FName ColumnId) const
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	return ColumnPtr.IsValid() && ColumnPtr->CanBeHidden() && ColumnPtr->IsVisible();
}

void SNetworkWasteView::HideColumn(const FName ColumnId)
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	if (!ColumnPtr.IsValid() || !ListHeaderRow.IsValid())
	{
		return;
	}
	ColumnPtr->Hide();
	ListHeaderRow->RemoveColumn(ColumnId);
}

bool SNetworkWasteView::IsColumnVisible(const FName ColumnId) const
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	return ColumnPtr.IsValid() && ColumnPtr->IsVisible();
}

bool SNetworkWasteView::CanToggleColumnVisibility(const FName ColumnId) const
{
	TSharedPtr<FTableColumn> ColumnPtr = Table->FindColumn(ColumnId);
	return ColumnPtr.IsValid() && ColumnPtr->CanBeHidden();
}

void SNetworkWasteView::ToggleColumnVisibility(const FName ColumnId)
{
	if (IsColumnVisible(ColumnId))
	{
		HideColumn(ColumnId);
	}
	else
	{
		ShowColumn(ColumnId);
	}
}

bool SNetworkWasteView::ContextMenu_ShowAllColumns_CanExecute() const
{
	for (const TSharedRef<FTableColumn>& ColumnRef : Table->GetColumns())
	{
		if (!ColumnRef->IsVisible())
		{
			return true;
		}
	}
	return false;
}

void SNetworkWasteView::ContextMenu_ShowAllColumns_Execute()
{
	for (const TSharedRef<FTableColumn>& ColumnRef : Table->GetColumns())
	{
		if (!ColumnRef->IsVisible())
		{
			ShowColumn(ColumnRef->GetId());
		}
	}
}

bool SNetworkWasteView::ContextMenu_ResetColumns_CanExecute() const
{
	return true;
}

void SNetworkWasteView::ContextMenu_ResetColumns_Execute()
{
	for (const TSharedRef<FTableColumn>& ColumnRef : Table->GetColumns())
	{
		const bool bShouldBeVisible = ColumnRef->ShouldBeVisible();
		const bool bIsVisible = ColumnRef->IsVisible();
		if (bShouldBeVisible && !bIsVisible)
		{
			ShowColumn(ColumnRef->GetId());
		}
		else if (!bShouldBeVisible && bIsVisible && ColumnRef->CanBeHidden())
		{
			HideColumn(ColumnRef->GetId());
		}
	}
}

void SNetworkWasteView::SearchBox_OnTextChanged(const FText& InFilterText)
{
	TextFilter->SetRawFilterText(InFilterText);
	if (SearchBox.IsValid())
	{
		SearchBox->SetError(TextFilter->GetFilterErrorText());
	}
	ApplyFiltering();
}

bool SNetworkWasteView::SearchBox_IsEnabled() const
{
	return AllItems.Num() > 0;
}

void SNetworkWasteView::HandleItemToStringArray(const FNetWasteNodePtr& NodePtr, TArray<FString>& OutSearchStrings) const
{
	if (NodePtr.IsValid())
	{
		OutSearchStrings.Add(NodePtr->GetDisplayName().ToString());
	}
}

void SNetworkWasteView::ApplyFiltering()
{
	FilteredItems.Reset();
	if (!Filters.IsValid())
	{
		FilteredItems = AllItems;
	}
	else
	{
		for (const FNetWasteNodePtr& Item : AllItems)
		{
			if (Filters->PassesAllFilters(Item))
			{
				FilteredItems.Add(Item);
			}
		}
	}

	if (ListView.IsValid())
	{
		FNetWasteNodePtr SelectedNode;
		if (SelectedTypeNameIndex.IsSet())
		{
			for (const FNetWasteNodePtr& Node : FilteredItems)
			{
				if (Node->GetTypeNameIndex() == SelectedTypeNameIndex.GetValue())
				{
					SelectedNode = Node;
					break;
				}
			}
		}
		if (SelectedNode)
		{
			ListView->SetSelection(SelectedNode, ESelectInfo::Direct);
		}
		else
		{
			bPropertyStatsDirty |= SelectedTypeNameIndex.IsSet();
			ListView->ClearSelection();
			SelectedTypeNameIndex.Reset();
			SelectedTypeName = FText::GetEmpty();
		}
		ListView->RequestListRefresh();
	}
	if (bPropertyStatsDirty)
	{
		RefreshPropertyStats();
	}
}

FText SNetworkWasteView::GetEmptyHintText() const
{
	if (ConnectionMode == TraceServices::ENetProfilerConnectionMode::Incoming)
	{
		return LOCTEXT("EmptyHint_IncomingMode",
			"Network Waste only applies to Outgoing replication — switch the connection mode to Outgoing.");
	}
	if (bStatsValid && AllItems.Num() > 0)
	{
		return FText::GetEmpty();
	}
	if (!bStatsValid)
	{
		return LOCTEXT("EmptyHint_NoSelection", "Select a packet range in the Packets view to populate this list.");
	}
	return LOCTEXT("EmptyHint_NoData", "No type-stats data in the selected range. Iris replication only.");
}

EVisibility SNetworkWasteView::GetEmptyHintVisibility() const
{
	if (ConnectionMode == TraceServices::ENetProfilerConnectionMode::Incoming)
	{
		return EVisibility::Visible;
	}
	return (AllItems.Num() == 0) ? EVisibility::Visible : EVisibility::Collapsed;
}

} // namespace UE::Insights::NetworkingProfiler

#undef LOCTEXT_NAMESPACE
