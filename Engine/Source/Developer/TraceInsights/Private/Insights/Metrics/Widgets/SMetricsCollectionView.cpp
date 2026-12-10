// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SMetricsCollectionView.h"

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Misc/StringBuilder.h"
#include "SlateOptMacros.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

// TraceServices
#include "Common/ProviderLock.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Model/Metrics.h"

// TraceInsightsCore
#include "InsightsCore/Common/InsightsCoreStyle.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/Metrics/ViewModels/MetricsTable.h"

#define LOCTEXT_NAMESPACE "UE::Insights::Metrics::SMetricsCollectionView"

namespace UE::Insights::Metrics
{

namespace MetricsColumns
{
	static const FName Metric("Metric");
	static const FName Value("Value");
	static const FName Name("Name");
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// SMetricsCollectionRow
////////////////////////////////////////////////////////////////////////////////////////////////////

class SMetricsCollectionRow : public SMultiColumnTableRow<TSharedPtr<FMetricRow>>
{
public:
	SLATE_BEGIN_ARGS(SMetricsCollectionRow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, TSharedPtr<FMetricRow> InRow, const TSharedRef<STableViewBase>& InOwnerTableView)
	{
		Row = InRow;
		SMultiColumnTableRow<TSharedPtr<FMetricRow>>::Construct(FSuperRowType::FArguments(), InOwnerTableView);
		// SMultiColumnTableRow::Construct does not forward base widget arguments such as ToolTipText.
		SetToolTipText(Row->ToolTip);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnName) override
	{
		if (Row->bIsGroupHeader)
		{
			if (ColumnName == MetricsColumns::Metric)
			{
				return SNew(STextBlock)
					.Text(Row->Label)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
					.Margin(FMargin(2.0f, 6.0f, 2.0f, 2.0f));
			}
			return SNullWidget::NullWidget;
		}

		FText Text;
		if (ColumnName == MetricsColumns::Metric)
		{
			Text = Row->Label;
		}
		else if (ColumnName == MetricsColumns::Value)
		{
			Text = Row->ValueText;
		}
		else if (ColumnName == MetricsColumns::Name)
		{
			Text = FText::FromString(Row->Name);
		}

		return SNew(STextBlock)
			.Text(Text)
			.Margin(FMargin(ColumnName == MetricsColumns::Metric ? 12.0f : 2.0f, 1.0f, 2.0f, 1.0f));
	}

private:
	TSharedPtr<FMetricRow> Row;
};

////////////////////////////////////////////////////////////////////////////////////////////////////
// SMetricsCollectionView
////////////////////////////////////////////////////////////////////////////////////////////////////

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SMetricsCollectionView::Construct(const FArguments& InArgs)
{
	bIsSimplifiedMode = FInsightsManager::Get()->IsInSimplifiedMode();
	NoSelectionText = InArgs._NoSelectionText.IsEmpty() ? LOCTEXT("NothingSelected", "Nothing selected.") : InArgs._NoSelectionText;

	SAssignNew(HeaderRow, SHeaderRow)
		+ SHeaderRow::Column(MetricsColumns::Metric)
		.DefaultLabel(LOCTEXT("MetricColumn", "Metric"))
		.FillWidth(0.55f)
		.MenuContent()
		[
			HeaderRow_GenerateColumnMenu(MetricsColumns::Metric)
		]

		+ SHeaderRow::Column(MetricsColumns::Value)
		.DefaultLabel(LOCTEXT("ValueColumn", "Value"))
		.FillWidth(0.45f)
		.MenuContent()
		[
			HeaderRow_GenerateColumnMenu(MetricsColumns::Value)
		];

	// Creators don't need the internal metric names.
	if (!bIsSimplifiedMode)
	{
		HeaderRow->AddColumn(SHeaderRow::Column(MetricsColumns::Name)
			.DefaultLabel(LOCTEXT("NameColumn", "Name"))
			.FillWidth(0.5f)
			.MenuContent()
			[
				HeaderRow_GenerateColumnMenu(MetricsColumns::Name)
			]);
		HeaderRow->SetShowGeneratedColumn(MetricsColumns::Name, false);
	}

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNullWidget::NullWidget
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("CopyButton", "Copy"))
				.ToolTipText(LOCTEXT("CopyButtonToolTip", "Copies the metrics to the clipboard as tab-separated text."))
				.OnClicked(this, &SMetricsCollectionView::Copy_OnClicked)
				.IsEnabled(this, &SMetricsCollectionView::Copy_IsEnabled)
			]
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SOverlay)

			+ SOverlay::Slot()
			[
				SAssignNew(ListView, SListView<TSharedPtr<FMetricRow>>)
				.ListItemsSource(&Rows)
				.SelectionMode(ESelectionMode::None)
				.OnGenerateRow(this, &SMetricsCollectionView::OnGenerateRow)
				.HeaderRow(HeaderRow.ToSharedRef())
			]

			+ SOverlay::Slot()
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(this, &SMetricsCollectionView::GetEmptyMessageText)
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility(this, &SMetricsCollectionView::GetEmptyMessageVisibility)
			]
		]
	];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::Reset()
{
	Input = FMetricsViewInput();
	bHasInput = false;
	bIsWatchingCollection = false;
	DisplayedNumTracedMetrics = INDEX_NONE;
	Rows.Reset();
	if (ListView)
	{
		ListView->RequestListRefresh();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::SetInput(FMetricsViewInput InInput)
{
	Input = MoveTemp(InInput);
	bHasInput = true;
	RebuildRows();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static int32 FindNumTracedMetrics(const TraceServices::IMetricsProvider& MetricsProvider, uint32 CollectionId)
{
	TraceServices::FProviderReadScopeLock ProviderReadScope(MetricsProvider);
	const TraceServices::IMetricsCollection* Collection = MetricsProvider.FindCollection(CollectionId);
	return Collection ? Collection->GetMetrics().Num() : INDEX_NONE;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	if (!bIsWatchingCollection)
	{
		return;
	}

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	const TraceServices::IMetricsProvider* MetricsProvider = Session.IsValid() ? TraceServices::ReadMetricsProvider(*Session.Get()) : nullptr;
	if (!MetricsProvider)
	{
		bIsWatchingCollection = false;
		return;
	}

	// Read before the collection, so that metrics traced just before analysis completes still reach a final check.
	const bool bIsAnalysisComplete = Session->IsAnalysisComplete();
	if (FindNumTracedMetrics(*MetricsProvider, Input.CollectionId) != DisplayedNumTracedMetrics)
	{
		RebuildRows();
	}
	else if (bIsAnalysisComplete)
	{
		bIsWatchingCollection = false;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::RebuildRows()
{
	Rows.Reset();
	bIsWatchingCollection = false;
	DisplayedNumTracedMetrics = INDEX_NONE;

	const TraceServices::IMetricsProvider* MetricsProvider = nullptr;
	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (Session.IsValid())
	{
		MetricsProvider = TraceServices::ReadMetricsProvider(*Session.Get());
	}

	if (MetricsProvider && Input.CollectionId != 0)
	{
		// Read before the collection, as in Tick.
		bIsWatchingCollection = !Session->IsAnalysisComplete();

		TraceServices::FProviderReadScopeLock ProviderReadScope(*MetricsProvider);
		const TraceServices::IMetricsCollection* Collection = MetricsProvider->FindCollection(Input.CollectionId);
		if (Collection)
		{
			DisplayedNumTracedMetrics = Collection->GetMetrics().Num();
		}
		BuildMetricRows(Collection, Input.ExtraMetrics, bIsSimplifiedMode, Rows);
		UE_LOGF(LogInsightsMetrics, Log, "Collection %u: %d traced metrics, %d rows shown.",
			Input.CollectionId, Collection ? Collection->GetMetrics().Num() : 0, Rows.Num());
	}
	else
	{
		BuildMetricRows(nullptr, Input.ExtraMetrics, bIsSimplifiedMode, Rows);
		UE_LOGF(LogInsightsMetrics, Log, "No metrics collection: %d rows shown.", Rows.Num());
	}

	ListView->RequestListRefresh();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<ITableRow> SMetricsCollectionView::OnGenerateRow(TSharedPtr<FMetricRow> InRow, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SMetricsCollectionRow, InRow, OwnerTable);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SMetricsCollectionView::Copy_OnClicked() const
{
	TStringBuilder<4096> Text;
	Text << TEXT("Group\tMetric\tValue\tName\tRaw Value\n");

	auto AppendField = [&Text](const FString& Value, TCHAR Terminator)
		{
			// A tab or line break in a value must not split the row.
			Text << Value.ReplaceCharWithEscapedChar() << Terminator;
		};

	FString CurrentGroup;
	for (const TSharedPtr<FMetricRow>& Row : Rows)
	{
		if (Row->bIsGroupHeader)
		{
			CurrentGroup = Row->Label.ToString();
			continue;
		}
		AppendField(CurrentGroup, TEXT('\t'));
		AppendField(Row->Label.ToString(), TEXT('\t'));
		AppendField(Row->ValueText.ToString(), TEXT('\t'));
		AppendField(Row->Name, TEXT('\t'));
		AppendField(Row->RawValue, TEXT('\n'));
	}

	FPlatformApplicationMisc::ClipboardCopy(*Text);
	return FReply::Handled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMetricsCollectionView::Copy_IsEnabled() const
{
	return !Rows.IsEmpty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

EVisibility SMetricsCollectionView::GetEmptyMessageVisibility() const
{
	return Rows.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FText SMetricsCollectionView::GetEmptyMessageText() const
{
	return bHasInput
		? LOCTEXT("NoMetrics", "No metrics available for this selection.")
		: NoSelectionText;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SMetricsCollectionView::HeaderRow_GenerateColumnMenu(FName ColumnId)
{
	constexpr bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);

	MenuBuilder.BeginSection("ColumnVisibility", LOCTEXT("ContextMenu_Section_ColumnVisibility", "Column Visibility"));
	{
		if (CanHideColumn(ColumnId))
		{
			MenuBuilder.AddMenuEntry
			(
				LOCTEXT("ContextMenu_HideColumn", "Hide"),
				LOCTEXT("ContextMenu_HideColumn_Desc", "Hides the selected column."),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SMetricsCollectionView::ToggleColumnVisibility, ColumnId)),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}

		MenuBuilder.AddSubMenu
		(
			LOCTEXT("ContextMenu_ViewColumn_SubMenu", "View Column"),
			LOCTEXT("ContextMenu_ViewColumn_SubMenu_Desc", "Hides or shows columns."),
			FNewMenuDelegate::CreateSP(this, &SMetricsCollectionView::HeaderRow_BuildViewColumnMenu),
			false,
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.ViewColumn")
		);

		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_ShowAllColumns", "Show All Columns"),
			LOCTEXT("ContextMenu_ShowAllColumns_Desc", "Shows all columns."),
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.ResetColumn"),
			FUIAction(FExecuteAction::CreateSP(this, &SMetricsCollectionView::ShowAllColumns)),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		MenuBuilder.AddMenuEntry
		(
			LOCTEXT("ContextMenu_ResetColumns", "Reset Columns to Default"),
			LOCTEXT("ContextMenu_ResetColumns_Desc", "Resets columns to default."),
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.ResetColumn"),
			FUIAction(FExecuteAction::CreateSP(this, &SMetricsCollectionView::ResetColumnsToDefault)),
			NAME_None,
			EUserInterfaceActionType::Button
		);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::HeaderRow_BuildViewColumnMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.BeginSection("Columns", LOCTEXT("ContextMenu_Section_Columns", "Columns"));
	for (const SHeaderRow::FColumn& Column : HeaderRow->GetColumns())
	{
		MenuBuilder.AddMenuEntry
		(
			Column.DefaultText.Get(),
			FText::GetEmpty(),
			FSlateIcon(),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &SMetricsCollectionView::ToggleColumnVisibility, Column.ColumnId),
				FCanExecuteAction::CreateSP(this, &SMetricsCollectionView::CanHideColumn, Column.ColumnId),
				FIsActionChecked::CreateSP(this, &SMetricsCollectionView::IsColumnVisible, Column.ColumnId)
			),
			NAME_None,
			EUserInterfaceActionType::ToggleButton
		);
	}
	MenuBuilder.EndSection();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMetricsCollectionView::CanHideColumn(FName ColumnId) const
{
	return ColumnId != MetricsColumns::Metric;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SMetricsCollectionView::IsColumnVisible(FName ColumnId) const
{
	return HeaderRow->IsColumnVisible(ColumnId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::ToggleColumnVisibility(FName ColumnId)
{
	if (CanHideColumn(ColumnId))
	{
		HeaderRow->SetShowGeneratedColumn(ColumnId, !HeaderRow->IsColumnVisible(ColumnId));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::ShowAllColumns()
{
	for (const SHeaderRow::FColumn& Column : HeaderRow->GetColumns())
	{
		HeaderRow->SetShowGeneratedColumn(Column.ColumnId, true);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SMetricsCollectionView::ResetColumnsToDefault()
{
	for (const SHeaderRow::FColumn& Column : HeaderRow->GetColumns())
	{
		HeaderRow->SetShowGeneratedColumn(Column.ColumnId, Column.ColumnId != MetricsColumns::Name);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::Metrics

#undef LOCTEXT_NAMESPACE
