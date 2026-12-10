// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SRenderTraceObjectView.h"
#include "IRenderTraceProvider.h"
#include "Common/ProviderLock.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Callstack.h"
#include "TraceServices/Model/Threads.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SRenderTraceObjectView"

namespace UE
{
namespace RenderTraceInsights
{

namespace RenderTraceObjectViewPrivate
{

// Column IDs encode the column index in the name number, so rows can map them back to cells without string parsing.
static FName GetColumnName(int32 ColumnIndex)
{
	return FName(TEXT("Column"), ColumnIndex + 1);
}

static int32 GetColumnIndex(const FName& ColumnName)
{
	return ColumnName.GetNumber() - 1;
}

static constexpr double RefreshInterval = 0.5;

// The data changes with almost every analyzed event, and each refresh rebuilds every row under the session read lock, which blocks the
// analysis. Refresh less often until the analysis is complete.
static constexpr double RefreshIntervalDuringAnalysis = 3.0;
static constexpr float FieldLabelWidth = 170.0f;

static const TArray<FRenderTraceColumn>& GetEventColumns()
{
	static const TArray<FRenderTraceColumn> Columns =
	{
		{ TEXT("Time"), 110.0f },
		{ TEXT("Thread"), 120.0f },
		{ TEXT("Event"), 170.0f },
		{ TEXT("Serial"), 80.0f },
		{ TEXT("Update"), 60.0f },
		{ TEXT("Related object"), 300.0f },
		{ TEXT("Summary"), 0.0f },
	};
	return Columns;
}

static FString ColumnsToText(TConstArrayView<FRenderTraceColumn> Columns)
{
	TArray<FString> Labels;
	for (const FRenderTraceColumn& Column : Columns)
	{
		Labels.Add(Column.Label);
	}
	return FString::Join(Labels, TEXT("\t"));
}

static TArray<FString> GetSearchableColumnLabels(TConstArrayView<FRenderTraceColumn> Columns)
{
	TArray<FString> Labels;
	for (const FRenderTraceColumn& Column : Columns)
	{
		if (Column.bSearchable)
		{
			Labels.Add(Column.Label);
		}
	}
	return Labels;
}

static bool DoesRowMatchFilter(TConstArrayView<FRenderTraceColumn> Columns, TConstArrayView<FString> Cells, const FString& Filter)
{
	const int32 NumColumns = FMath::Min(Columns.Num(), Cells.Num());
	for (int32 ColumnIndex = 0; ColumnIndex < NumColumns; ++ColumnIndex)
	{
		if (Columns[ColumnIndex].bSearchable && Cells[ColumnIndex].Contains(Filter, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}

class SRenderTraceListRow : public SMultiColumnTableRow<FRenderTraceListItemPtr>
{
public:
	SLATE_BEGIN_ARGS(SRenderTraceListRow) {}
		SLATE_ARGUMENT(FRenderTraceListItemPtr, Item)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Item = InArgs._Item;
		SMultiColumnTableRow<FRenderTraceListItemPtr>::Construct(FSuperRowType::FArguments(), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		const int32 ColumnIndex = GetColumnIndex(ColumnName);
		const FText CellText = Item.IsValid() && Item->Cells.IsValidIndex(ColumnIndex) ? FText::FromString(Item->Cells[ColumnIndex]) : FText::GetEmpty();

		return SNew(SBox)
			.Padding(FMargin(4.0f, 1.0f))
			[
				SNew(STextBlock)
				.Text(CellText)
				.ToolTipText(CellText)
			];
	}

private:
	FRenderTraceListItemPtr Item;
};

} //namespace RenderTraceObjectViewPrivate

FString FRenderTraceReadContext::GetThreadName(uint32 ThreadID) const
{
	const TCHAR* ThreadName = TraceServices::ReadThreadProvider(Session).GetThreadName(ThreadID);
	return ThreadName ? FString(ThreadName) : FString::Printf(TEXT("Thread %u"), ThreadID);
}

void SRenderTraceObjectView::ConstructView(const FOnRenderTraceNavigate& InOnNavigate)
{
	OnNavigate = InOnNavigate;
	ListColumns = GetListColumns();
	EventTypes = GetEventTypes();
	TableDescs = GetTables();
	TableItems.SetNum(TableDescs.Num());
	TableLists.SetNum(TableDescs.Num());
	TableDetailsBoxes.SetNum(TableDescs.Num());
	TableFilters.SetNum(TableDescs.Num());
	SelectedTableRows.Init(INDEX_NONE, TableDescs.Num());

	for (const FRenderTraceEventType& EventType : EventTypes)
	{
		if (EventType.bVisibleByDefault)
		{
			VisibleEventTypes.Add(EventType.Name);
		}
	}

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			ConstructToolbar()
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			+ SSplitter::Slot()
			.Value(0.35f)
			[
				ConstructObjectList()
			]
			+ SSplitter::Slot()
			.Value(0.65f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Horizontal)
				+ SSplitter::Slot()
				.Value(0.35f)
				[
					ConstructSummary()
				]
				+ SSplitter::Slot()
				.Value(0.65f)
				[
					ConstructPages()
				]
			]
		]
	];

	Refresh(true);
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructToolbar()
{
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 2.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Back", "Back"))
			.ToolTipText(LOCTEXT("BackTooltip", "Select the previous object in the navigation history."))
			.IsEnabled_Lambda([this]() { return HistoryIndex > 0; })
			.OnClicked_Lambda([this]() { NavigateHistory(-1); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.0f, 0.0f, 8.0f, 0.0f)
		[
			SNew(SButton)
			.Text(LOCTEXT("Forward", "Forward"))
			.ToolTipText(LOCTEXT("ForwardTooltip", "Select the next object in the navigation history."))
			.IsEnabled_Lambda([this]() { return HistoryIndex + 1 < History.Num(); })
			.OnClicked_Lambda([this]() { NavigateHistory(1); return FReply::Handled(); })
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SAssignNew(AddressFilterBox, SSearchBox)
			.HintText(HasAddresses() ? LOCTEXT("AddressFilterHint", "Filter by address (hex, e.g. 000001C5DA9C6480)") : LOCTEXT("IDFilterHint", "Filter by ID"))
			.OnTextChanged(this, &SRenderTraceObjectView::OnAddressFilterChanged)
		]
		+ SHorizontalBox::Slot()
		.FillWidth(1.0f)
		.Padding(0.0f, 0.0f, 4.0f, 0.0f)
		[
			SAssignNew(NameFilterBox, SSearchBox)
			.HintText(LOCTEXT("NameFilterHint", "Filter by name"))
			.OnTextChanged(this, &SRenderTraceObjectView::OnNameFilterChanged)
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text_Lambda([this]() { return FText::Format(LOCTEXT("ObjectCount", "{0} of {1} instances"), ObjectItems.Num(), ObjectRows.Num()); })
		];
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructObjectList()
{
	return SAssignNew(ObjectList, SListView<FRenderTraceListItemPtr>)
		.ListItemsSource(&ObjectItems)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SRenderTraceObjectView::GenerateRow)
		.OnSelectionChanged(this, &SRenderTraceObjectView::OnObjectSelectionChanged)
		.HeaderRow(ConstructHeaderRow(ListColumns));
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructSummary()
{
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("SummaryTitle", "Summary"))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopySummary", "Copy Summary"))
				.IsEnabled_Lambda([this]() { return SelectedObjectID != INVALID_EVENT_ID; })
				.OnClicked_Lambda([this]() { CopyToClipboard(GetSummaryText()); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			.Padding(4.0f)
			[
				SAssignNew(SummaryBox, SVerticalBox)
			]
		];
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructPages()
{
	TSharedRef<SHorizontalBox> TabBar = SNew(SHorizontalBox);
	SAssignNew(PageSwitcher, SWidgetSwitcher);

	TArray<FString> PageTitles;
	PageTitles.Add(TEXT("Events"));
	for (const FRenderTraceTableDesc& TableDesc : TableDescs)
	{
		PageTitles.Add(TableDesc.Title);
	}

	for (int32 PageIndex = 0; PageIndex < PageTitles.Num(); ++PageIndex)
	{
		TabBar->AddSlot()
			.AutoWidth()
			.Padding(0.0f, 0.0f, 2.0f, 0.0f)
			[
				SNew(SCheckBox)
				.Style(FAppStyle::Get(), "ToggleButtonCheckbox")
				.Visibility_Lambda([this, PageIndex]() { return PageIndex == 0 || IsTableVisible(PageIndex - 1) ? EVisibility::Visible : EVisibility::Collapsed; })
				.IsChecked_Lambda([this, PageIndex]() { return PageSwitcher->GetActiveWidgetIndex() == PageIndex ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, PageIndex](ECheckBoxState) { PageSwitcher->SetActiveWidgetIndex(PageIndex); })
				[
					SNew(SBox)
					.Padding(FMargin(8.0f, 2.0f))
					[
						SNew(STextBlock)
						.Text(FText::FromString(PageTitles[PageIndex]))
					]
				]
			];

		PageSwitcher->AddSlot()
		[
			PageIndex == 0 ? ConstructEventsPage() : ConstructTablePage(PageIndex - 1)
		];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			TabBar
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			PageSwitcher.ToSharedRef()
		];
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructEventsPage()
{
	SAssignNew(EventFilterBox, SWrapBox)
		.UseAllottedSize(true);

	for (const FRenderTraceEventType& EventType : EventTypes)
	{
		const FName TypeName = EventType.Name;
		EventFilterBox->AddSlot()
			.Padding(0.0f, 0.0f, 8.0f, 0.0f)
			[
				SNew(SCheckBox)
				.IsChecked_Lambda([this, TypeName]() { return VisibleEventTypes.Contains(TypeName) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, TypeName](ECheckBoxState NewState)
				{
					if (NewState == ECheckBoxState::Checked)
					{
						VisibleEventTypes.Add(TypeName);
					}
					else
					{
						VisibleEventTypes.Remove(TypeName);
					}
					ApplyEventFilters();
				})
				[
					SNew(STextBlock)
					.Text(FText::FromString(EventType.Label))
				]
			];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			[
				EventFilterBox.ToSharedRef()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyEvents", "Copy Events"))
				.ToolTipText(LOCTEXT("CopyEventsTooltip", "Copy the events currently shown in the list as tab-separated text."))
				.IsEnabled_Lambda([this]() { return !EventItems.IsEmpty(); })
				.OnClicked_Lambda([this]() { CopyToClipboard(GetEventsText()); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			+ SSplitter::Slot()
			.Value(0.6f)
			[
				SAssignNew(EventList, SListView<FRenderTraceListItemPtr>)
				.ListItemsSource(&EventItems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SRenderTraceObjectView::GenerateRow)
				.OnSelectionChanged(this, &SRenderTraceObjectView::OnEventSelectionChanged)
				.HeaderRow(ConstructHeaderRow(RenderTraceObjectViewPrivate::GetEventColumns()))
			]
			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SNew(SSplitter)
				.Orientation(Orient_Horizontal)
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("EventDetailsTitle", "Event details"))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("CopyDetails", "Copy Details"))
							.ToolTipText(LOCTEXT("CopyDetailsTooltip", "Copy the details of the selected event, including its callstack."))
							.IsEnabled_Lambda([this]() { return SelectedEventIndex != INDEX_NONE; })
							.OnClicked_Lambda([this]() { CopyToClipboard(GetSelectedEventText()); return FReply::Handled(); })
						]
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						SNew(SScrollBox)
						+ SScrollBox::Slot()
						.Padding(4.0f)
						[
							SAssignNew(EventDetailsBox, SVerticalBox)
						]
					]
				]
				+ SSplitter::Slot()
				.Value(0.5f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot()
					.AutoHeight()
					.Padding(2.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.FillWidth(1.0f)
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
							.Text(LOCTEXT("CallstackTitle", "Callstack"))
							.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						[
							SNew(SButton)
							.Text(LOCTEXT("CopyCallstack", "Copy Callstack"))
							.IsEnabled_Lambda([this]() { return DisplayedCallstackID != 0; })
							.OnClicked_Lambda([this]() { CopyToClipboard(CallstackText->GetText().ToString()); return FReply::Handled(); })
						]
					]
					+ SVerticalBox::Slot()
					.FillHeight(1.0f)
					[
						SAssignNew(CallstackText, SMultiLineEditableTextBox)
						.IsReadOnly(true)
						.AutoWrapText(false)
					]
				]
			]
		];
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructTablePage(int32 TableIndex)
{
	const TArray<FString> SearchableLabels = RenderTraceObjectViewPrivate::GetSearchableColumnLabels(TableDescs[TableIndex].Columns);
	TSharedRef<SWidget> FilterWidget = SNew(SSpacer);
	if (!SearchableLabels.IsEmpty())
	{
		FilterWidget = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(SSearchBox)
				.HintText(FText::Format(LOCTEXT("TableFilterHint", "Filter by {0}"), FText::FromString(FString::Join(SearchableLabels, TEXT(", ")))))
				.OnTextChanged_Lambda([this, TableIndex](const FText& Text)
				{
					// Addresses are displayed without a prefix, accept them pasted from a debugger too.
					FString Filter = Text.ToString().TrimStartAndEnd();
					Filter.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
					TableFilters[TableIndex] = MoveTemp(Filter);
					ApplyTableFilter(TableIndex);
				})
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text_Lambda([this, TableIndex]()
				{
					const int32 NumRows = Details.Tables.IsValidIndex(TableIndex) ? Details.Tables[TableIndex].Rows.Num() : 0;
					return FText::Format(LOCTEXT("TableRowCount", "{0} of {1} rows"), TableItems[TableIndex].Num(), NumRows);
				})
			];
	}

	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				FilterWidget
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(FText::Format(LOCTEXT("CopyTable", "Copy {0}"), FText::FromString(TableDescs[TableIndex].Title)))
				.IsEnabled_Lambda([this, TableIndex]() { return !TableItems[TableIndex].IsEmpty(); })
				.OnClicked_Lambda([this, TableIndex]() { CopyToClipboard(GetTableText(TableIndex)); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Vertical)
			+ SSplitter::Slot()
			.Value(0.6f)
			[
				SAssignNew(TableLists[TableIndex], SListView<FRenderTraceListItemPtr>)
				.ListItemsSource(&TableItems[TableIndex])
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &SRenderTraceObjectView::GenerateRow)
				.OnSelectionChanged_Lambda([this, TableIndex](FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo) { OnTableSelectionChanged(Item, SelectInfo, TableIndex); })
				.HeaderRow(ConstructHeaderRow(TableDescs[TableIndex].Columns))
			]
			+ SSplitter::Slot()
			.Value(0.4f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(2.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("RowDetailsTitle", "Row details"))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.Text(LOCTEXT("CopyRowDetails", "Copy Details"))
						.IsEnabled_Lambda([this, TableIndex]() { return SelectedTableRows[TableIndex] != INDEX_NONE; })
						.OnClicked_Lambda([this, TableIndex]() { CopyToClipboard(GetSelectedTableRowText(TableIndex)); return FReply::Handled(); })
					]
				]
				+ SVerticalBox::Slot()
				.FillHeight(1.0f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					.Padding(4.0f)
					[
						SAssignNew(TableDetailsBoxes[TableIndex], SVerticalBox)
					]
				]
			]
		];
}

TSharedRef<SHeaderRow> SRenderTraceObjectView::ConstructHeaderRow(TConstArrayView<FRenderTraceColumn> Columns) const
{
	TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow);
	for (int32 ColumnIndex = 0; ColumnIndex < Columns.Num(); ++ColumnIndex)
	{
		const FRenderTraceColumn& Column = Columns[ColumnIndex];
		SHeaderRow::FColumn::FArguments ColumnArgs;
		ColumnArgs.ColumnId(RenderTraceObjectViewPrivate::GetColumnName(ColumnIndex));
		ColumnArgs.DefaultLabel(FText::FromString(Column.Label));
		if (Column.Width > 0.0f)
		{
			ColumnArgs.ManualWidth(Column.Width);
		}
		else
		{
			ColumnArgs.FillWidth(1.0f);
		}
		HeaderRow->AddColumn(ColumnArgs);
	}
	return HeaderRow;
}

TSharedRef<SWidget> SRenderTraceObjectView::ConstructFields(TConstArrayView<FRenderTraceField> Fields)
{
	TSharedRef<SVerticalBox> FieldsBox = SNew(SVerticalBox);
	for (const FRenderTraceField& Field : Fields)
	{
		// Values are read-only editable text so they can be selected and copied. Links go next to them, because a hyperlink can't
		// be selected.
		TSharedRef<SHorizontalBox> FieldRow = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SBox)
				.WidthOverride(RenderTraceObjectViewPrivate::FieldLabelWidth)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Field.Label))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SEditableText)
				.IsReadOnly(true)
				.Text(FText::FromString(Field.Value))
			];

		if (Field.Link.IsSet())
		{
			// Captured by value, the fields are rebuilt on every refresh.
			const FRenderTraceLink Link = Field.Link;
			FieldRow->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(6.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(SHyperlink)
					.Text(LOCTEXT("Link", "(link)"))
					.ToolTipText(Link.bIsTime ? LOCTEXT("TimeLinkTooltip", "Show this time in the timing view.")
						: Link.bIsEvent ? LOCTEXT("EventLinkTooltip", "Select this event in the Events tab.")
						: LOCTEXT("ObjectLinkTooltip", "Select this object in its view."))
					.OnNavigate(FSimpleDelegate::CreateSPLambda(this, [this, Link]() { FollowLink(Link); }))
				];
		}

		// The value and link size to their content, so the link sits right after the value it belongs to. This takes the rest.
		FieldRow->AddSlot()
			.FillWidth(1.0f)
			[
				SNew(SSpacer)
			];

		FieldsBox->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 1.0f)
			[
				FieldRow
			];
	}
	return FieldsBox;
}

void SRenderTraceObjectView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (InCurrentTime >= NextRefreshTime)
	{
		Refresh(false);

		const TSharedPtr<const TraceServices::IAnalysisSession> Session = CachedSession.Pin();
		const bool bIsAnalysisComplete = !Session.IsValid() || Session->IsAnalysisComplete();
		NextRefreshTime = InCurrentTime + (bIsAnalysisComplete ? RenderTraceObjectViewPrivate::RefreshInterval : RenderTraceObjectViewPrivate::RefreshIntervalDuringAnalysis);

		// Symbols are resolved asynchronously, keep refreshing the callstack until they're all done.
		if (bCallstackPending)
		{
			RefreshCallstack();
		}
	}
}

TSharedPtr<const TraceServices::IAnalysisSession> SRenderTraceObjectView::GetAnalysisSession() const
{
	const IUnrealInsightsModule* InsightsModule = FModuleManager::GetModulePtr<IUnrealInsightsModule>(TEXT("TraceInsights"));
	return InsightsModule ? InsightsModule->GetAnalysisSession() : nullptr;
}

void SRenderTraceObjectView::Refresh(bool bForce)
{
	const TSharedPtr<const TraceServices::IAnalysisSession> Session = GetAnalysisSession();
	if (Session != CachedSession.Pin())
	{
		CachedSession = Session;
		CachedModCount = ~0ull;
		SelectedObjectID = INVALID_EVENT_ID;
		SelectedEventID = INVALID_EVENT_ID;
		History.Reset();
		HistoryIndex = INDEX_NONE;
		bForce = true;
	}

	TArray<FRenderTraceObjectRow> NewRows;
	bool bHasData = false;
	if (Session.IsValid())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		if (const IRenderTraceProvider* Provider = ReadRenderTraceProvider(*Session))
		{
			TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
			const uint64 ModCount = Provider->GetMaterialCacheModCount();
			if (!bForce && ModCount == CachedModCount)
			{
				return;
			}

			CachedModCount = ModCount;
			const FRenderTraceReadContext Context{ *Provider, *Session };
			ReadObjectRows(Context, NewRows);
			bHasData = true;
		}
	}

	if (!bHasData && !bForce)
	{
		return;
	}

	ObjectRows = MoveTemp(NewRows);

	// Group the instances of each address together, most recent first, since the latest instance is usually the one of interest.
	ObjectRows.StableSort([](const FRenderTraceObjectRow& A, const FRenderTraceObjectRow& B)
	{
		return A.Address != B.Address ? A.Address < B.Address : A.ID > B.ID;
	});

	ApplyObjectFilters();
	RefreshDetails();
}

void SRenderTraceObjectView::RefreshDetails()
{
	Details = FRenderTraceObjectDetails();

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = CachedSession.Pin();
	if (SelectedObjectID != INVALID_EVENT_ID && Session.IsValid())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		if (const IRenderTraceProvider* Provider = ReadRenderTraceProvider(*Session))
		{
			TraceServices::FProviderReadScopeLock ProviderReadScope(*Provider);
			const FRenderTraceReadContext Context{ *Provider, *Session };
			ReadObjectDetails(Context, SelectedObjectID, Details);
		}
	}

	RefreshSummaryWidgets();
	ApplyEventFilters();

	for (int32 TableIndex = 0; TableIndex < TableItems.Num(); ++TableIndex)
	{
		ApplyTableFilter(TableIndex);
	}

	// The Events page is always available, so fall back to it when the new selection hides the active table.
	const int32 ActivePageIndex = PageSwitcher.IsValid() ? PageSwitcher->GetActiveWidgetIndex() : 0;
	if (ActivePageIndex > 0 && !IsTableVisible(ActivePageIndex - 1))
	{
		PageSwitcher->SetActiveWidgetIndex(0);
	}
}

bool SRenderTraceObjectView::IsTableVisible(int32 TableIndex) const
{
	return !Details.Tables.IsValidIndex(TableIndex) || Details.Tables[TableIndex].bVisible;
}

void SRenderTraceObjectView::ApplyObjectFilters()
{
	FString NormalizedAddressFilter = AddressFilter.TrimStartAndEnd();
	NormalizedAddressFilter.RemoveFromStart(TEXT("0x"), ESearchCase::IgnoreCase);
	NormalizedAddressFilter.ToUpperInline();

	FRenderTraceListItemPtr SelectedItem;
	ObjectItems.Reset();
	for (int32 RowIndex = 0; RowIndex < ObjectRows.Num(); ++RowIndex)
	{
		const FRenderTraceObjectRow& Row = ObjectRows[RowIndex];
		if (!NormalizedAddressFilter.IsEmpty())
		{
			const FString AddressText = HasAddresses() ? RenderTraceFormat::Address(Row.Address) : FString::Printf(TEXT("%llu"), Row.Address);
			if (!AddressText.Contains(NormalizedAddressFilter, ESearchCase::CaseSensitive))
			{
				continue;
			}
		}

		if (!NameFilter.IsEmpty() && !Row.Name.Contains(NameFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}

		FRenderTraceListItemPtr Item = MakeShared<FRenderTraceListItem>();
		Item->SourceIndex = RowIndex;
		Item->Cells = Row.Cells;
		ObjectItems.Add(Item);

		if (Row.ID == SelectedObjectID)
		{
			SelectedItem = Item;
		}
	}

	if (ObjectList.IsValid())
	{
		ObjectList->RequestListRefresh();
		if (SelectedItem.IsValid())
		{
			ObjectList->SetSelection(SelectedItem, ESelectInfo::Direct);
		}
		else
		{
			ObjectList->ClearSelection();
		}
	}
}

void SRenderTraceObjectView::ApplyEventFilters()
{
	// The selection is kept by event ID, because refreshes rebuild the rows, and filtering changes their indices in the list.
	FRenderTraceListItemPtr SelectedItem;
	SelectedEventIndex = INDEX_NONE;

	EventItems.Reset();
	for (int32 EventIndex = 0; EventIndex < Details.Events.Num(); ++EventIndex)
	{
		const FRenderTraceEventRow& Row = Details.Events[EventIndex];
		if (!VisibleEventTypes.Contains(Row.Type))
		{
			continue;
		}

		FRenderTraceListItemPtr Item = MakeShared<FRenderTraceListItem>();
		Item->SourceIndex = EventIndex;
		Item->Cells = { Row.Time, Row.Thread, Row.Event, Row.Serial, Row.Update, Row.Related, Row.Summary };
		EventItems.Add(Item);

		if (Row.EventID == SelectedEventID)
		{
			SelectedItem = Item;
			SelectedEventIndex = EventIndex;
		}
	}

	if (EventList.IsValid())
	{
		EventList->RequestListRefresh();
		if (SelectedItem.IsValid())
		{
			EventList->SetSelection(SelectedItem, ESelectInfo::Direct);
		}
		else
		{
			EventList->ClearSelection();
		}
	}

	RefreshSelectedEvent();
}

void SRenderTraceObjectView::RefreshSummaryWidgets()
{
	if (!SummaryBox.IsValid())
	{
		return;
	}

	SummaryBox->ClearChildren();
	for (const FRenderTraceSection& Section : Details.Summary)
	{
		SummaryBox->AddSlot()
			.AutoHeight()
			.Padding(0.0f, 6.0f, 0.0f, 2.0f)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Section.Title))
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			];

		SummaryBox->AddSlot()
			.AutoHeight()
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				ConstructFields(Section.Fields)
			];
	}
}

void SRenderTraceObjectView::RefreshSelectedEvent()
{
	if (EventDetailsBox.IsValid())
	{
		EventDetailsBox->ClearChildren();
		if (Details.Events.IsValidIndex(SelectedEventIndex))
		{
			const FRenderTraceEventRow& Row = Details.Events[SelectedEventIndex];

			TArray<FRenderTraceField> Fields;
			AddField(Fields, TEXT("Event"), Row.Event);
			AddField(Fields, TEXT("Time"), Row.Time);
			AddField(Fields, TEXT("Thread"), Row.Thread);
			if (!Row.Serial.IsEmpty())
			{
				AddField(Fields, TEXT("Serial"), Row.Serial);
			}
			if (!Row.Update.IsEmpty())
			{
				AddField(Fields, TEXT("Update"), Row.Update, Row.UpdateLink);
			}
			if (!Row.Related.IsEmpty())
			{
				AddField(Fields, TEXT("Related object"), Row.Related, Row.RelatedLink);
			}
			Fields.Append(Row.Details);

			EventDetailsBox->AddSlot()
				.AutoHeight()
				[
					ConstructFields(Fields)
				];
		}
	}

	RefreshCallstack();
}

void SRenderTraceObjectView::RefreshCallstack()
{
	const bool bHasEvent = Details.Events.IsValidIndex(SelectedEventIndex);
	DisplayedCallstackID = bHasEvent ? Details.Events[SelectedEventIndex].CallstackID : 0;
	bCallstackPending = false;

	FString Text;
	if (!bHasEvent)
	{
		Text = FString();
	}
	else if (DisplayedCallstackID == 0)
	{
		Text = TEXT("No callstack was recorded for this event.");
	}
	else if (const TSharedPtr<const TraceServices::IAnalysisSession> Session = CachedSession.Pin())
	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session);
		const TraceServices::ICallstacksProvider* CallstacksProvider = TraceServices::ReadCallstacksProvider(*Session);
		const TraceServices::FCallstack* Callstack = CallstacksProvider ? CallstacksProvider->GetCallstack(DisplayedCallstackID) : nullptr;
		if (!Callstack || Callstack->IsEmpty())
		{
			Text = FString::Printf(TEXT("Callstack %u is not in the trace. Is the callstack trace channel enabled?"), DisplayedCallstackID);
		}
		else
		{
			const uint32 NumFrames = Callstack->Num();
			for (uint32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
			{
				const TraceServices::FStackFrame* Frame = Callstack->Frame(static_cast<uint8>(FrameIndex));
				const TraceServices::FResolvedSymbol* Symbol = Frame ? Frame->Symbol : nullptr;
				const TraceServices::ESymbolQueryResult Result = Symbol ? Symbol->GetResult() : TraceServices::ESymbolQueryResult::NotFound;
				if (Result == TraceServices::ESymbolQueryResult::OK)
				{
					Text += FString::Printf(TEXT("%s    [%s:%u]\n"), Symbol->Name, Symbol->File, Symbol->Line);
				}
				else
				{
					bCallstackPending |= Result == TraceServices::ESymbolQueryResult::Pending;
					Text += FString::Printf(TEXT("0x%llX    (%s)\n"), Frame ? Frame->Addr : 0ull, TraceServices::QueryResultToString(Result));
				}
			}
		}
	}

	if (CallstackText.IsValid())
	{
		CallstackText->SetText(FText::FromString(Text));
	}
}

void SRenderTraceObjectView::SetSelectedObject(uint32 ID, bool bRecordHistory)
{
	if (bRecordHistory && ID != INVALID_EVENT_ID && (!History.IsValidIndex(HistoryIndex) || History[HistoryIndex] != ID))
	{
		History.SetNum(HistoryIndex + 1);
		History.Add(ID);
		HistoryIndex = History.Num() - 1;
	}

	if (ID != SelectedObjectID)
	{
		SelectedObjectID = ID;
		SelectedEventID = INVALID_EVENT_ID;
		for (int32& SelectedRow : SelectedTableRows)
		{
			SelectedRow = INDEX_NONE;
		}
		RefreshDetails();
	}
}

void SRenderTraceObjectView::SelectEvent(uint32 EventID)
{
	const int32 EventIndex = Details.Events.IndexOfByPredicate([EventID](const FRenderTraceEventRow& Row)
	{
		return Row.EventID == EventID;
	});

	if (EventIndex == INDEX_NONE)
	{
		return;
	}

	// The event may be of a type which is filtered out, show it rather than failing silently.
	VisibleEventTypes.Add(Details.Events[EventIndex].Type);
	SelectedEventID = EventID;
	ApplyEventFilters();
	PageSwitcher->SetActiveWidgetIndex(0);

	for (const FRenderTraceListItemPtr& Item : EventItems)
	{
		if (Item->SourceIndex == EventIndex)
		{
			EventList->RequestScrollIntoView(Item);
			break;
		}
	}
}

void SRenderTraceObjectView::ApplyTableFilter(int32 TableIndex)
{
	const TArray<FRenderTraceColumn>& Columns = TableDescs[TableIndex].Columns;
	const FString& Filter = TableFilters[TableIndex];

	// The selection is kept by row index, which filtering doesn't change. A row hidden by the filter loses the selection, so the
	// details pane never shows a row which isn't in the list.
	FRenderTraceListItemPtr SelectedItem;
	TableItems[TableIndex].Reset();
	if (Details.Tables.IsValidIndex(TableIndex))
	{
		const TArray<FRenderTraceTableRow>& Rows = Details.Tables[TableIndex].Rows;
		for (int32 RowIndex = 0; RowIndex < Rows.Num(); ++RowIndex)
		{
			if (!Filter.IsEmpty() && !RenderTraceObjectViewPrivate::DoesRowMatchFilter(Columns, Rows[RowIndex].Cells, Filter))
			{
				continue;
			}

			FRenderTraceListItemPtr Item = MakeShared<FRenderTraceListItem>();
			Item->SourceIndex = RowIndex;
			Item->Cells = Rows[RowIndex].Cells;
			TableItems[TableIndex].Add(Item);

			if (RowIndex == SelectedTableRows[TableIndex])
			{
				SelectedItem = Item;
			}
		}
	}

	if (!SelectedItem.IsValid())
	{
		SelectedTableRows[TableIndex] = INDEX_NONE;
	}

	if (TableLists[TableIndex].IsValid())
	{
		TableLists[TableIndex]->RequestListRefresh();
		if (SelectedItem.IsValid())
		{
			TableLists[TableIndex]->SetSelection(SelectedItem, ESelectInfo::Direct);
		}
		else
		{
			TableLists[TableIndex]->ClearSelection();
		}
	}

	RefreshTableDetails(TableIndex);
}

void SRenderTraceObjectView::RefreshTableDetails(int32 TableIndex)
{
	if (TableDetailsBoxes[TableIndex].IsValid())
	{
		TableDetailsBoxes[TableIndex]->ClearChildren();
		if (SelectedTableRows[TableIndex] != INDEX_NONE)
		{
			TableDetailsBoxes[TableIndex]->AddSlot()
				.AutoHeight()
				[
					ConstructFields(GetSelectedTableRowFields(TableIndex))
				];
		}
	}
}

TArray<FRenderTraceField> SRenderTraceObjectView::GetSelectedTableRowFields(int32 TableIndex) const
{
	TArray<FRenderTraceField> Fields;
	const int32 RowIndex = SelectedTableRows[TableIndex];
	if (!Details.Tables.IsValidIndex(TableIndex) || !Details.Tables[TableIndex].Rows.IsValidIndex(RowIndex))
	{
		return Fields;
	}

	const FRenderTraceTable& Table = Details.Tables[TableIndex];
	const FRenderTraceTableRow& Row = Table.Rows[RowIndex];
	if (!Row.Details.IsEmpty())
	{
		return Row.Details;
	}

	for (int32 CellIndex = 0; CellIndex < Row.Cells.Num(); ++CellIndex)
	{
		AddField(Fields, Table.Columns.IsValidIndex(CellIndex) ? Table.Columns[CellIndex] : FString(), Row.Cells[CellIndex], CellIndex == 0 ? Row.Link : FRenderTraceLink());
	}
	return Fields;
}

void SRenderTraceObjectView::SelectObject(uint32 ID)
{
	if (ObjectRows.IsEmpty())
	{
		Refresh(true);
	}

	const bool bIsListed = ObjectItems.ContainsByPredicate([this, ID](const FRenderTraceListItemPtr& Item)
	{
		return ObjectRows[Item->SourceIndex].ID == ID;
	});

	if (!bIsListed)
	{
		// Clear the filter state directly rather than relying on SetText broadcasting OnTextChanged; the filters are reapplied below.
		AddressFilter.Reset();
		NameFilter.Reset();
		AddressFilterBox->SetText(FText::GetEmpty());
		NameFilterBox->SetText(FText::GetEmpty());
	}

	SetSelectedObject(ID, true);
	ApplyObjectFilters();

	for (const FRenderTraceListItemPtr& Item : ObjectItems)
	{
		if (ObjectRows[Item->SourceIndex].ID == ID)
		{
			ObjectList->RequestScrollIntoView(Item);
			break;
		}
	}
}

void SRenderTraceObjectView::OnObjectSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo)
{
	// Direct selections come from restoring the selection after a refresh.
	if (SelectInfo != ESelectInfo::Direct && Item.IsValid())
	{
		SetSelectedObject(ObjectRows[Item->SourceIndex].ID, true);
	}
}

void SRenderTraceObjectView::OnEventSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo != ESelectInfo::Direct)
	{
		SelectedEventIndex = Item.IsValid() ? Item->SourceIndex : INDEX_NONE;
		SelectedEventID = Details.Events.IsValidIndex(SelectedEventIndex) ? Details.Events[SelectedEventIndex].EventID : INVALID_EVENT_ID;
		RefreshSelectedEvent();
	}
}

void SRenderTraceObjectView::OnTableSelectionChanged(FRenderTraceListItemPtr Item, ESelectInfo::Type SelectInfo, int32 TableIndex)
{
	if (SelectInfo != ESelectInfo::Direct)
	{
		SelectedTableRows[TableIndex] = Item.IsValid() ? Item->SourceIndex : INDEX_NONE;
		RefreshTableDetails(TableIndex);
	}
}

void SRenderTraceObjectView::OnAddressFilterChanged(const FText& Text)
{
	AddressFilter = Text.ToString();
	ApplyObjectFilters();
}

void SRenderTraceObjectView::OnNameFilterChanged(const FText& Text)
{
	NameFilter = Text.ToString().TrimStartAndEnd();
	ApplyObjectFilters();
}

void SRenderTraceObjectView::FollowLink(const FRenderTraceLink& Link)
{
	if (!Link.IsSet())
	{
		return;
	}

	if (Link.bIsEvent)
	{
		SelectEvent(Link.ID);
	}
	else if (!Link.bIsTime && Link.Kind == GetObjectKind())
	{
		SelectObject(Link.ID);
	}
	else
	{
		OnNavigate.ExecuteIfBound(Link);
	}
}

void SRenderTraceObjectView::NavigateHistory(int32 Delta)
{
	const int32 NewIndex = HistoryIndex + Delta;
	if (History.IsValidIndex(NewIndex))
	{
		HistoryIndex = NewIndex;
		SetSelectedObject(History[HistoryIndex], false);
		ApplyObjectFilters();
	}
}

TSharedRef<ITableRow> SRenderTraceObjectView::GenerateRow(FRenderTraceListItemPtr Item, const TSharedRef<STableViewBase>& OwnerTable) const
{
	return SNew(RenderTraceObjectViewPrivate::SRenderTraceListRow, OwnerTable)
		.Item(Item);
}

FString SRenderTraceObjectView::FieldsToText(TConstArrayView<FRenderTraceField> Fields, const FString& Indent)
{
	FString Text;
	for (const FRenderTraceField& Field : Fields)
	{
		Text += FString::Printf(TEXT("%s%s: %s\n"), *Indent, *Field.Label, *Field.Value);
	}
	return Text;
}

FString SRenderTraceObjectView::GetSelectionHeading() const
{
	for (const FRenderTraceObjectRow& Row : ObjectRows)
	{
		if (Row.ID == SelectedObjectID)
		{
			const FString AddressText = HasAddresses() ? RenderTraceFormat::Address(Row.Address) : FString::Printf(TEXT("%llu"), Row.Address);
			return FString::Printf(TEXT("%s %s (ID %u)\n"), *GetObjectTypeName(), *AddressText, Row.ID);
		}
	}
	return FString::Printf(TEXT("%s ID %u\n"), *GetObjectTypeName(), SelectedObjectID);
}

FString SRenderTraceObjectView::GetSummaryText() const
{
	FString Text = GetSelectionHeading();
	for (const FRenderTraceSection& Section : Details.Summary)
	{
		Text += FString::Printf(TEXT("\n%s\n"), *Section.Title);
		Text += FieldsToText(Section.Fields, TEXT("    "));
	}
	return Text;
}

FString SRenderTraceObjectView::GetEventsText() const
{
	FString Text = GetSelectionHeading();
	Text += RenderTraceObjectViewPrivate::ColumnsToText(RenderTraceObjectViewPrivate::GetEventColumns()) + TEXT("\n");
	for (const FRenderTraceListItemPtr& Item : EventItems)
	{
		Text += FString::Join(Item->Cells, TEXT("\t")) + TEXT("\n");
	}
	return Text;
}

FString SRenderTraceObjectView::GetSelectedEventText() const
{
	if (!Details.Events.IsValidIndex(SelectedEventIndex))
	{
		return FString();
	}

	const FRenderTraceEventRow& Row = Details.Events[SelectedEventIndex];
	FString Text = GetSelectionHeading();
	Text += FString::Printf(TEXT("%s at %s on %s\n"), *Row.Event, *Row.Time, *Row.Thread);
	if (!Row.Serial.IsEmpty())
	{
		Text += FString::Printf(TEXT("    Serial: %s\n"), *Row.Serial);
	}
	if (!Row.Update.IsEmpty())
	{
		Text += FString::Printf(TEXT("    Update: %s\n"), *Row.Update);
	}
	if (!Row.Related.IsEmpty())
	{
		Text += FString::Printf(TEXT("    Related object: %s\n"), *Row.Related);
	}
	Text += FieldsToText(Row.Details, TEXT("    "));

	if (DisplayedCallstackID != 0 && CallstackText.IsValid())
	{
		Text += TEXT("Callstack:\n") + CallstackText->GetText().ToString();
	}
	return Text;
}

FString SRenderTraceObjectView::GetTableText(int32 TableIndex) const
{
	FString Text = GetSelectionHeading();
	Text += RenderTraceObjectViewPrivate::ColumnsToText(TableDescs[TableIndex].Columns) + TEXT("\n");
	for (const FRenderTraceListItemPtr& Item : TableItems[TableIndex])
	{
		Text += FString::Join(Item->Cells, TEXT("\t")) + TEXT("\n");
	}
	return Text;
}

FString SRenderTraceObjectView::GetSelectedTableRowText(int32 TableIndex) const
{
	FString Text = GetSelectionHeading();
	Text += FString::Printf(TEXT("%s row\n"), *TableDescs[TableIndex].Title);
	Text += FieldsToText(GetSelectedTableRowFields(TableIndex), TEXT("    "));
	return Text;
}

void SRenderTraceObjectView::CopyToClipboard(const FString& Text) const
{
	FPlatformApplicationMisc::ClipboardCopy(*Text);
}

} //namespace RenderTraceInsights
} //namespace UE

#undef LOCTEXT_NAMESPACE
