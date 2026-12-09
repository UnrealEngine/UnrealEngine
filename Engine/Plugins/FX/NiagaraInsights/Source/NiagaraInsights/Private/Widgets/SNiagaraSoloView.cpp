// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraSoloView.h"

#include "NiagaraInsightsModule.h"
#include "NiagaraTimingViewExtender.h"
#include "NiagaraTimingViewSession.h"

#include "Insights/IUnrealInsightsModule.h"
#include "Internationalization/Text.h"
#include "Layout/Margin.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "Styling/SlateColor.h"
#include "TraceServices/Model/AnalysisSession.h"

#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraSoloView"

namespace UE::NiagaraInsights
{

static const FName ColId_System(TEXT("System"));
static const FName ColId_Runs(TEXT("Runs"));
static const FName ColId_Stuck(TEXT("Stuck"));
static const FName ColId_LongestStuck(TEXT("LongestStuck"));
static const FName ColId_Longest(TEXT("Longest"));
static const FName ColId_Total(TEXT("Total"));
static const FName ColId_Retries(TEXT("Retries"));
static const FName ColId_NeverRan(TEXT("NeverRan"));
static const FName ColId_PeakInstances(TEXT("PeakInstances"));
static const FName ColId_AvgInstances(TEXT("AvgInstances"));
static const FName ColId_Reasons(TEXT("Reasons"));

static FText MakeSecondsText(double Seconds)
{
	return FText::FromString(FString::Printf(TEXT("%.2f s"), Seconds));
}

static FText MakeInstanceCountText(double Count)
{
	return FText::FromString(FString::Printf(TEXT("%.1f"), Count));
}

/** Per-reason breakdown, which is what keeps the table down to a single reasons column. */
static FText MakeRowTooltip(const FSoloAssetReport& Row)
{
	TStringBuilder<512> Tooltip;
	Tooltip.Append(Row.SystemName);
	Tooltip.Appendf(TEXT("\n\n%d run(s), %d still in solo at the end of the range."), Row.NumRuns, Row.NumStuckRuns);
	Tooltip.Appendf(TEXT("\nUp to %d instance(s) in solo at once, %.1f on average over the %.2f s any were."),
		Row.PeakConcurrentInstances, Row.GetAverageConcurrentInstances(), Row.ConcurrentSpanSeconds);
	if (Row.NumRunsNeverRan > 0)
	{
		Tooltip.Appendf(TEXT("\n%d run(s) never got a running instance, so they were stuck before they ever simulated."), Row.NumRunsNeverRan);
	}
	if (Row.NumActivateRetries > 0)
	{
		Tooltip.Appendf(TEXT("\n%d Activate retries while already needing solo, which is what waiting on PSO precaching or compilation looks like."), Row.NumActivateRetries);
	}
	Tooltip.Append(TEXT("\n\nTime per reason:"));
	for (int32 BitIndex = 0; BitIndex < NumSoloReasonBits; ++BitIndex)
	{
		if (Row.ReasonSeconds[BitIndex] > 0.0)
		{
			Tooltip.Appendf(TEXT("\n  %s: %.2f s"), GSoloReasonNames[BitIndex], Row.ReasonSeconds[BitIndex]);
		}
	}
	return FText::FromString(Tooltip.ToString());
}

/** One asset's solo totals as a table row. */
class SNiagaraSoloTableRow : public SMultiColumnTableRow<FSoloAssetReportPtr>
{
public:
	SLATE_BEGIN_ARGS(SNiagaraSoloTableRow) {}
		SLATE_ARGUMENT(FSoloAssetReportPtr, Row)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Row = InArgs._Row;
		SMultiColumnTableRow::Construct(SMultiColumnTableRow::FArguments(), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnId) override
	{
		if (!Row.IsValid())
		{
			return SNullWidget::NullWidget;
		}

		const FMargin CellPad(4.f, 2.f);
		const FText Tooltip = MakeRowTooltip(*Row);

		if (ColumnId == ColId_System)
		{
			return SNew(SBox).Padding(CellPad)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Row->SystemName))
					.ToolTipText(Tooltip)
				];
		}
		if (ColumnId == ColId_Runs)
		{
			return MakeNumberCell(FText::AsNumber(Row->NumRuns), Tooltip, /*bEmphasised*/ false);
		}
		if (ColumnId == ColId_Stuck)
		{
			return MakeNumberCell(FText::AsNumber(Row->NumStuckRuns), Tooltip, Row->NumStuckRuns > 0);
		}
		if (ColumnId == ColId_LongestStuck)
		{
			return MakeNumberCell(MakeSecondsText(Row->LongestStuckSeconds), Tooltip, Row->LongestStuckSeconds > 0.0);
		}
		if (ColumnId == ColId_Longest)
		{
			return MakeNumberCell(MakeSecondsText(Row->LongestRunSeconds), Tooltip, /*bEmphasised*/ false);
		}
		if (ColumnId == ColId_Total)
		{
			return MakeNumberCell(MakeSecondsText(Row->TotalSoloSeconds), Tooltip, /*bEmphasised*/ false);
		}
		if (ColumnId == ColId_Retries)
		{
			return MakeNumberCell(FText::AsNumber(Row->NumActivateRetries), Tooltip, /*bEmphasised*/ false);
		}
		if (ColumnId == ColId_NeverRan)
		{
			return MakeNumberCell(FText::AsNumber(Row->NumRunsNeverRan), Tooltip, Row->NumRunsNeverRan > 0);
		}
		if (ColumnId == ColId_PeakInstances)
		{
			return MakeNumberCell(FText::AsNumber(Row->PeakConcurrentInstances), Tooltip, Row->PeakConcurrentInstances > 1);
		}
		if (ColumnId == ColId_AvgInstances)
		{
			return MakeNumberCell(MakeInstanceCountText(Row->GetAverageConcurrentInstances()), Tooltip, /*bEmphasised*/ false);
		}
		if (ColumnId == ColId_Reasons)
		{
			return SNew(SBox).Padding(CellPad)
				[
					SNew(STextBlock)
					.Text(FText::FromString(LexToString(Row->ReasonMask)))
					.ToolTipText(Tooltip)
				];
		}
		return SNullWidget::NullWidget;
	}

private:
	TSharedRef<SWidget> MakeNumberCell(const FText& Value, const FText& Tooltip, bool bEmphasised)
	{
		return SNew(SBox).Padding(FMargin(4.f, 2.f)).HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(Value)
				.ToolTipText(Tooltip)
				.ColorAndOpacity(bEmphasised ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
			];
	}

	FSoloAssetReportPtr Row;
};

void SNiagaraSoloView::Construct(const FArguments& InArgs)
{
	SortColumnId = ColId_LongestStuck;

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.f, 4.f, 4.f, 2.f)
		[
			MakeRangeHeaderBar()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			SAssignNew(ListView, SListView<FSoloAssetReportPtr>)
			.ListItemsSource(&Rows)
			.HeaderRow(MakeHeaderRow())
			.OnGenerateRow(this, &SNiagaraSoloView::OnGenerateRow)
		]
	];

	TryBindToActiveSession();

	if (FModuleManager::Get().IsModuleLoaded("NiagaraInsights"))
	{
		FNiagaraInsightsModule& Module = FNiagaraInsightsModule::Get();
		Module.GetTimingViewExtender().OnSessionBegun.AddSP(this, &SNiagaraSoloView::OnNiagaraTimingSessionBegun);
		Module.GetTimingViewExtender().OnSessionEnded.AddSP(this, &SNiagaraSoloView::OnNiagaraTimingSessionEnded);
	}
}

SNiagaraSoloView::~SNiagaraSoloView()
{
	UnbindCurrentSession();

	if (FModuleManager::Get().IsModuleLoaded("NiagaraInsights"))
	{
		FNiagaraInsightsModule& Module = FNiagaraInsightsModule::Get();
		Module.GetTimingViewExtender().OnSessionBegun.RemoveAll(this);
		Module.GetTimingViewExtender().OnSessionEnded.RemoveAll(this);
	}
}

void SNiagaraSoloView::TryBindToActiveSession()
{
	if (!FModuleManager::Get().IsModuleLoaded("NiagaraInsights"))
	{
		return;
	}

	FNiagaraTimingViewSession* Session = FNiagaraInsightsModule::Get().GetTimingViewExtender().FindFirstActiveSession();
	if (Session && Session != BoundSession)
	{
		UnbindCurrentSession();

		BoundSession = Session;
		RangeChangedHandle = Session->OnRangeChanged.AddSP(this, &SNiagaraSoloView::OnTimingRangeChanged);
		RefreshFromSession(*Session);
	}
}

void SNiagaraSoloView::OnNiagaraTimingSessionBegun(FNiagaraTimingViewSession& Session)
{
	if (&Session == BoundSession)
	{
		return;
	}
	UnbindCurrentSession();

	BoundSession = &Session;
	RangeChangedHandle = Session.OnRangeChanged.AddSP(this, &SNiagaraSoloView::OnTimingRangeChanged);
	RefreshFromSession(Session);
}

void SNiagaraSoloView::RefreshFromSession(const FNiagaraTimingViewSession& Session)
{
	// The tab is usually summoned after the range was picked, so adopt whatever is already selected.
	const double StartTime = Session.GetSelectionStartTime();
	const double EndTime = Session.GetSelectionEndTime();
	if (EndTime > StartTime)
	{
		RebuildReport(StartTime, EndTime);
	}
	else
	{
		ClearReport();
	}
}

void SNiagaraSoloView::OnNiagaraTimingSessionEnded(FNiagaraTimingViewSession& Session)
{
	if (&Session == BoundSession)
	{
		UnbindCurrentSession();
		// Rows outlive the trace they came from otherwise, and would be read as belonging to the next one.
		ClearReport();
	}
}

void SNiagaraSoloView::ClearReport()
{
	Rows.Reset();
	if (RangeTextWidget.IsValid())
	{
		RangeTextWidget->SetText(LOCTEXT("NoRange", "No range selected"));
	}
	if (SummaryTextWidget.IsValid())
	{
		SummaryTextWidget->SetText(LOCTEXT("NoSession", "No active Niagara session"));
	}
	if (TotalsTextWidget.IsValid())
	{
		TotalsTextWidget->SetText(FText::GetEmpty());
	}
	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

void SNiagaraSoloView::UnbindCurrentSession()
{
	if (BoundSession)
	{
		BoundSession->OnRangeChanged.Remove(RangeChangedHandle);
		BoundSession = nullptr;
	}
	RangeChangedHandle.Reset();
}

void SNiagaraSoloView::OnTimingRangeChanged(double StartTime, double EndTime)
{
	RebuildReport(StartTime, EndTime);
}

TSharedRef<SWidget> SNiagaraSoloView::MakeRangeHeaderBar()
{
	return SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(0.f, 0.f, 16.f, 0.f)
			[
				SAssignNew(RangeTextWidget, STextBlock)
				.Text(LOCTEXT("NoRange", "No range selected"))
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SAssignNew(SummaryTextWidget, STextBlock)
				.Text(LOCTEXT("NoSession", "No active Niagara session"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SAssignNew(TotalsTextWidget, STextBlock)
			.Text(FText::GetEmpty())
		];
}

TSharedRef<SHeaderRow> SNiagaraSoloView::MakeHeaderRow()
{
	return SNew(SHeaderRow)

		+ SHeaderRow::Column(ColId_System)
			.DefaultLabel(LOCTEXT("Col_System", "System"))
			.FillWidth(1.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_System)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Stuck)
			.DefaultLabel(LOCTEXT("Col_Stuck", "Stuck"))
			.DefaultTooltip(LOCTEXT("Col_StuckTooltip", "Instances still needing solo mode at the end of the selected range."))
			.FixedWidth(60.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_Stuck)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_LongestStuck)
			.DefaultLabel(LOCTEXT("Col_LongestStuck", "Longest Stuck"))
			.DefaultTooltip(LOCTEXT("Col_LongestStuckTooltip", "Longest single run that was still in solo mode at the end of the range."))
			.FixedWidth(100.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_LongestStuck)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_PeakInstances)
			.DefaultLabel(LOCTEXT("Col_PeakInstances", "Peak"))
			.DefaultTooltip(LOCTEXT("Col_PeakInstancesTooltip", "Most instances of this asset in solo mode at the same moment, which is the solo tick count in the worst frame."))
			.FixedWidth(60.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_PeakInstances)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_AvgInstances)
			.DefaultLabel(LOCTEXT("Col_AvgInstances", "Avg"))
			.DefaultTooltip(LOCTEXT("Col_AvgInstancesTooltip", "Mean instances in solo mode while any were, rather than averaged over the whole range."))
			.FixedWidth(60.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_AvgInstances)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_NeverRan)
			.DefaultLabel(LOCTEXT("Col_NeverRan", "Never Ran"))
			.DefaultTooltip(LOCTEXT("Col_NeverRanTooltip", "Runs where no instance ever started simulating, which is what a permanent wait on PSO precaching looks like."))
			.FixedWidth(80.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_NeverRan)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Retries)
			.DefaultLabel(LOCTEXT("Col_Retries", "Retries"))
			.DefaultTooltip(LOCTEXT("Col_RetriesTooltip", "Activate re-entries while already needing solo mode. A large count means something never became ready."))
			.FixedWidth(70.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_Retries)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Runs)
			.DefaultLabel(LOCTEXT("Col_Runs", "Runs"))
			.DefaultTooltip(LOCTEXT("Col_RunsTooltip", "Distinct periods spent needing solo mode, across every instance of this asset."))
			.FixedWidth(60.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_Runs)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Longest)
			.DefaultLabel(LOCTEXT("Col_Longest", "Longest"))
			.DefaultTooltip(LOCTEXT("Col_LongestTooltip", "Longest single run, whether or not it resolved."))
			.FixedWidth(90.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_Longest)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Total)
			.DefaultLabel(LOCTEXT("Col_Total", "Total"))
			.DefaultTooltip(LOCTEXT("Col_TotalTooltip", "Instance-seconds spent in solo mode, so concurrent instances can push this past the length of the range."))
			.FixedWidth(90.f)
			.SortMode(this, &SNiagaraSoloView::GetColumnSortMode, ColId_Total)
			.OnSort(this, &SNiagaraSoloView::OnColumnSortModeChanged)

		+ SHeaderRow::Column(ColId_Reasons)
			.DefaultLabel(LOCTEXT("Col_Reasons", "Reasons"))
			.DefaultTooltip(LOCTEXT("Col_ReasonsTooltip", "Union of every reason seen. Hover a row for the time spent under each one."))
			.FillWidth(0.6f);
}

TSharedRef<ITableRow> SNiagaraSoloView::OnGenerateRow(FSoloAssetReportPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SNiagaraSoloTableRow, OwnerTable)
		.Row(Item);
}

void SNiagaraSoloView::RebuildReport(double StartTime, double EndTime)
{
	Rows.Reset();

	if (RangeTextWidget.IsValid())
	{
		RangeTextWidget->SetText(FText::FromString(
			FString::Printf(TEXT("Range: %.4f s  to  %.4f s   (%.4f s)"), StartTime, EndTime, EndTime - StartTime)));
	}

	TSharedPtr<const TraceServices::IAnalysisSession> AnalysisSession;
	if (FModuleManager::Get().IsModuleLoaded("TraceInsights"))
	{
		IUnrealInsightsModule& InsightsModule = FModuleManager::LoadModuleChecked<IUnrealInsightsModule>("TraceInsights");
		AnalysisSession = InsightsModule.GetAnalysisSession();
	}

	if (!AnalysisSession.IsValid())
	{
		if (SummaryTextWidget.IsValid())
		{
			SummaryTextWidget->SetText(LOCTEXT("NoSession", "No active Niagara session"));
		}
		if (TotalsTextWidget.IsValid())
		{
			TotalsTextWidget->SetText(FText::GetEmpty());
		}
		if (ListView.IsValid())
		{
			ListView->RequestListRefresh();
		}
		return;
	}

	FSoloReport Report = BuildSoloAssetReport(*AnalysisSession, StartTime, EndTime);

	int32 NumStuckAssets = 0;
	int32 TotalRuns = 0;
	int32 TotalStuckRuns = 0;
	int32 TotalRetries = 0;
	double TotalSoloSeconds = 0.0;
	double LongestRunSeconds = 0.0;
	for (FSoloAssetReport& Asset : Report.Assets)
	{
		if (Asset.NumStuckRuns > 0)
		{
			++NumStuckAssets;
		}
		TotalRuns += Asset.NumRuns;
		TotalStuckRuns += Asset.NumStuckRuns;
		TotalRetries += Asset.NumActivateRetries;
		TotalSoloSeconds += Asset.TotalSoloSeconds;
		LongestRunSeconds = FMath::Max(LongestRunSeconds, Asset.LongestRunSeconds);
		Rows.Add(MakeShared<FSoloAssetReport>(MoveTemp(Asset)));
	}

	if (TotalsTextWidget.IsValid())
	{
		if (Rows.Num() == 0)
		{
			TotalsTextWidget->SetText(FText::GetEmpty());
		}
		else
		{
			const double AverageConcurrentInstances = Report.ConcurrentSpanSeconds > 0.0 ? TotalSoloSeconds / Report.ConcurrentSpanSeconds : 0.0;
			TotalsTextWidget->SetText(FText::FromString(FString::Printf(
				TEXT("All systems: %d run(s), %d stuck  |  peak %d instance(s) in solo at once, %.1f on average over the %.2f s any were  |  longest %.2f s, %.2f instance-seconds, %d retries"),
				TotalRuns, TotalStuckRuns,
				Report.PeakConcurrentInstances, AverageConcurrentInstances, Report.ConcurrentSpanSeconds,
				LongestRunSeconds, TotalSoloSeconds, TotalRetries)));
		}
	}

	if (SummaryTextWidget.IsValid())
	{
		// An empty table means no solo or no trace data, so say which.
		if (Report.NumComponentEvents == 0)
		{
			SummaryTextWidget->SetText(LOCTEXT("NoComponentEvents",
				"No Niagara component events in this range - if the whole trace is empty, the Niagara trace channel was not enabled"));
		}
		else
		{
			SummaryTextWidget->SetText(FText::FromString(FString::Printf(
				TEXT("%d asset(s) needed solo, %d still in solo at the end  |  %d events, %d of %d activates needed solo"),
				Rows.Num(), NumStuckAssets, Report.NumComponentEvents, Report.NumActivateEventsNeedingSolo, Report.NumActivateEvents)));
		}
	}

	SortRows();
}

void SNiagaraSoloView::SortRows()
{
	const bool bAscending = SortMode == EColumnSortMode::Ascending;
	Rows.Sort(
		[this, bAscending](const FSoloAssetReportPtr& Lhs, const FSoloAssetReportPtr& Rhs)
		{
			if (SortColumnId == ColId_System)
			{
				const int32 Compare = Lhs->SystemName.Compare(Rhs->SystemName);
				return bAscending ? Compare < 0 : Compare > 0;
			}

			double LhsValue = 0.0;
			double RhsValue = 0.0;
			if (SortColumnId == ColId_Runs)
			{
				LhsValue = Lhs->NumRuns;
				RhsValue = Rhs->NumRuns;
			}
			else if (SortColumnId == ColId_Stuck)
			{
				LhsValue = Lhs->NumStuckRuns;
				RhsValue = Rhs->NumStuckRuns;
			}
			else if (SortColumnId == ColId_Longest)
			{
				LhsValue = Lhs->LongestRunSeconds;
				RhsValue = Rhs->LongestRunSeconds;
			}
			else if (SortColumnId == ColId_Total)
			{
				LhsValue = Lhs->TotalSoloSeconds;
				RhsValue = Rhs->TotalSoloSeconds;
			}
			else if (SortColumnId == ColId_Retries)
			{
				LhsValue = Lhs->NumActivateRetries;
				RhsValue = Rhs->NumActivateRetries;
			}
			else if (SortColumnId == ColId_NeverRan)
			{
				LhsValue = Lhs->NumRunsNeverRan;
				RhsValue = Rhs->NumRunsNeverRan;
			}
			else if (SortColumnId == ColId_PeakInstances)
			{
				LhsValue = Lhs->PeakConcurrentInstances;
				RhsValue = Rhs->PeakConcurrentInstances;
			}
			else if (SortColumnId == ColId_AvgInstances)
			{
				LhsValue = Lhs->GetAverageConcurrentInstances();
				RhsValue = Rhs->GetAverageConcurrentInstances();
			}
			else
			{
				LhsValue = Lhs->LongestStuckSeconds;
				RhsValue = Rhs->LongestStuckSeconds;
			}

			// Columns that saturate at zero tie constantly, so break on the report's own ranking.
			if (LhsValue == RhsValue)
			{
				return Lhs->TotalSoloSeconds > Rhs->TotalSoloSeconds;
			}
			return bAscending ? LhsValue < RhsValue : LhsValue > RhsValue;
		}
	);

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

EColumnSortMode::Type SNiagaraSoloView::GetColumnSortMode(FName ColumnId) const
{
	return ColumnId == SortColumnId ? SortMode : EColumnSortMode::None;
}

void SNiagaraSoloView::OnColumnSortModeChanged(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type NewSortMode)
{
	SortColumnId = ColumnId;
	SortMode = NewSortMode;
	SortRows();
}

} // namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
