// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SNiagaraRangeStatsView.h"

#include "NiagaraInsightsCommon.h"
#include "NiagaraInsightsModule.h"
#include "NiagaraTimingViewExtender.h"
#include "NiagaraTimingViewSession.h"

#include "Insights/IUnrealInsightsModule.h"
#include "Layout/Margin.h"
#include "Modules/ModuleManager.h"
#include "Styling/SlateColor.h"
#include "TraceServices/Model/AnalysisSession.h"

#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SNiagaraRangeStatsView"

namespace UE::NiagaraInsights
{

static const FName StatsColId_Rank(TEXT("Rank"));
static const FName StatsColId_System(TEXT("System"));

static FText FormatValue(double Value, ENiagaraStatUnit Unit)
{
	switch (Unit)
	{
		case ENiagaraStatUnit::Milliseconds:
		{
			return FText::FromString(FString::Printf(TEXT("%.3f"), Value));
		}
		case ENiagaraStatUnit::Bytes:
		{
			return FText::AsMemory(uint64(FMath::Max(0.0, Value)));
		}
		default:
		{
			return FText::FromString(FString::Printf(TEXT("%.1f"), Value));
		}
	}
}

/** The sort column is labelled by the mode, since the section title already names the metric. */
static FText MakeSortColumnLabel(ENiagaraStatMetric Metric, ENiagaraStatMode Mode, ENiagaraStatUnit Unit)
{
	FText ModeLabel;
	switch (Mode)
	{
		case ENiagaraStatMode::AveragePerFrame:
		{
			ModeLabel = LOCTEXT("ModeLabel_Average", "Avg / Frame");
			break;
		}
		case ENiagaraStatMode::PeakFrame:
		{
			ModeLabel = LOCTEXT("ModeLabel_Peak", "Peak Frame");
			break;
		}
		default:
		{
			ModeLabel = IsGaugeMetric(Metric) ? LOCTEXT("ModeLabel_Peak", "Peak Frame") : LOCTEXT("ModeLabel_Total", "Total");
			break;
		}
	}

	if (Unit == ENiagaraStatUnit::Milliseconds)
	{
		return FText::Format(LOCTEXT("SortColumnLabelMs", "{0} (ms)"), ModeLabel);
	}
	return ModeLabel;
}

static FNiagaraStatsColumnDesc MakeColumn(const TCHAR* Id, FText Label, FText Tooltip, ENiagaraStatMetric Metric, ENiagaraStatUnit Unit, bool bIsDetail)
{
	FNiagaraStatsColumnDesc Column;
	Column.Id = FName(Id);
	Column.Label = MoveTemp(Label);
	Column.Tooltip = MoveTemp(Tooltip);
	Column.Metric = Metric;
	Column.Unit = Unit;
	Column.bIsDetail = bIsDetail;
	return Column;
}

static TArray<FNiagaraStatsTableDesc> MakeTableDescs()
{
	const bool bOverview = false;
	const bool bDetail = true;

	TArray<FNiagaraStatsTableDesc> Descs;

	FNiagaraStatsTableDesc& Instances = Descs.AddDefaulted_GetRef();
	Instances.Title = LOCTEXT("Table_Instances", "Instances");
	Instances.HeaderColor = Common::Color_InstanceCount;
	Instances.SortMetric = ENiagaraStatMetric::InstancesGT;
	Instances.Columns =
	{
		MakeColumn(TEXT("InstancesGT"), LOCTEXT("Col_InstancesGT", "Instances"),
			LOCTEXT("Col_InstancesGTTip", "Live instances counted on the game thread."),
			ENiagaraStatMetric::InstancesGT, ENiagaraStatUnit::Count, bOverview),
		MakeColumn(TEXT("InstancesGameThread"), LOCTEXT("Col_GTms", "GT (ms)"),
			LOCTEXT("Col_GTmsTip", "Game thread cost of these instances, for context."),
			ENiagaraStatMetric::GameThreadTotal, ENiagaraStatUnit::Milliseconds, bOverview),
		MakeColumn(TEXT("InstancesRT"), LOCTEXT("Col_InstancesRT", "Render"),
			LOCTEXT("Col_InstancesRTTip", "Instances counted on the render thread."),
			ENiagaraStatMetric::InstancesRT, ENiagaraStatUnit::Count, bDetail),
		MakeColumn(TEXT("InstancesGpu"), LOCTEXT("Col_InstancesGpu", "GPU"),
			LOCTEXT("Col_InstancesGpuTip", "Instances simulating on the GPU."),
			ENiagaraStatMetric::InstancesGpu, ENiagaraStatUnit::Count, bDetail),
	};

	FNiagaraStatsTableDesc& GameThread = Descs.AddDefaulted_GetRef();
	GameThread.Title = LOCTEXT("Table_GameThread", "Game Thread");
	GameThread.HeaderColor = Common::Color_GTCostTotal;
	GameThread.SortMetric = ENiagaraStatMetric::GameThreadTotal;
	GameThread.Columns =
	{
		MakeColumn(TEXT("GameThreadTotal"), LOCTEXT("Col_GameThread", "Game Thread"),
			LOCTEXT("Col_GameThreadTip", "Tick, concurrent work, finalize, end of frame, activation and waits combined."),
			ENiagaraStatMetric::GameThreadTotal, ENiagaraStatUnit::Milliseconds, bOverview),
		MakeColumn(TEXT("GameThreadInstances"), LOCTEXT("Col_Instances", "Instances"),
			LOCTEXT("Col_InstancesTip", "Live instances, for context."),
			ENiagaraStatMetric::InstancesGT, ENiagaraStatUnit::Count, bOverview),
		MakeColumn(TEXT("TickGameThread"), LOCTEXT("Col_TickGT", "Tick GT"),
			LOCTEXT("Col_TickGTTip", "Game thread half of the tick."),
			ENiagaraStatMetric::TickGameThread, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("TickConcurrent"), LOCTEXT("Col_Concurrent", "Concurrent"),
			LOCTEXT("Col_ConcurrentTip", "Work dispatched to worker threads. High here is cheap on the game thread but still costs the frame."),
			ENiagaraStatMetric::TickConcurrent, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("Finalize"), LOCTEXT("Col_Finalize", "Finalize"),
			LOCTEXT("Col_FinalizeTip", "Game thread work to consume the concurrent results."),
			ENiagaraStatMetric::Finalize, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("EndOfFrame"), LOCTEXT("Col_EndOfFrame", "End of Frame"),
			LOCTEXT("Col_EndOfFrameTip", "End of frame update."),
			ENiagaraStatMetric::EndOfFrame, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("Activation"), LOCTEXT("Col_Activation", "Activation"),
			LOCTEXT("Col_ActivationTip", "Cost of activating instances. High here means churn rather than steady state cost."),
			ENiagaraStatMetric::Activation, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("Wait"), LOCTEXT("Col_Wait", "Wait"),
			LOCTEXT("Col_WaitTip", "Game thread stalled waiting on concurrent work to finish."),
			ENiagaraStatMetric::Wait, ENiagaraStatUnit::Milliseconds, bDetail),
	};

	FNiagaraStatsTableDesc& RenderThread = Descs.AddDefaulted_GetRef();
	RenderThread.Title = LOCTEXT("Table_RenderThread", "Render Thread");
	RenderThread.HeaderColor = Common::Color_RTCostTotal;
	RenderThread.SortMetric = ENiagaraStatMetric::RenderThreadTotal;
	RenderThread.Columns =
	{
		MakeColumn(TEXT("RenderThreadTotal"), LOCTEXT("Col_RenderThread", "Render Thread"),
			LOCTEXT("Col_RenderThreadTip", "Render update and GetDynamicMeshElements combined."),
			ENiagaraStatMetric::RenderThreadTotal, ENiagaraStatUnit::Milliseconds, bOverview),
		MakeColumn(TEXT("RenderThreadInstances"), LOCTEXT("Col_Instances", "Instances"),
			LOCTEXT("Col_InstancesRTTip", "Instances counted on the render thread."),
			ENiagaraStatMetric::InstancesRT, ENiagaraStatUnit::Count, bOverview),
		MakeColumn(TEXT("RenderUpdate"), LOCTEXT("Col_RenderUpdate", "Render Update"),
			LOCTEXT("Col_RenderUpdateTip", "Pushing simulation results into the render proxy."),
			ENiagaraStatMetric::RenderUpdate, ENiagaraStatUnit::Milliseconds, bDetail),
		MakeColumn(TEXT("GetDynamicMeshElements"), LOCTEXT("Col_GDME", "GDME"),
			LOCTEXT("Col_GDMETip", "GetDynamicMeshElements. Scales with the number of views, so split screen doubles it."),
			ENiagaraStatMetric::GetDynamicMeshElements, ENiagaraStatUnit::Milliseconds, bDetail),
	};

	FNiagaraStatsTableDesc& Gpu = Descs.AddDefaulted_GetRef();
	Gpu.Title = LOCTEXT("Table_Gpu", "GPU");
	Gpu.HeaderColor = Common::Color_GpuCostTotal;
	Gpu.SortMetric = ENiagaraStatMetric::GpuTime;
	Gpu.Columns =
	{
		MakeColumn(TEXT("GpuTime"), LOCTEXT("Col_Gpu", "GPU"),
			LOCTEXT("Col_GpuTip", "GPU simulation time."),
			ENiagaraStatMetric::GpuTime, ENiagaraStatUnit::Milliseconds, bOverview),
		MakeColumn(TEXT("GpuInstances"), LOCTEXT("Col_Instances", "Instances"),
			LOCTEXT("Col_InstancesGpuTip", "Instances simulating on the GPU."),
			ENiagaraStatMetric::InstancesGpu, ENiagaraStatUnit::Count, bOverview),
	};

	FNiagaraStatsTableDesc& Memory = Descs.AddDefaulted_GetRef();
	Memory.Title = LOCTEXT("Table_Memory", "Memory");
	Memory.HeaderColor = Common::Color_MemoryCostTotal;
	Memory.SortMetric = ENiagaraStatMetric::Memory;
	Memory.Columns =
	{
		MakeColumn(TEXT("Memory"), LOCTEXT("Col_Memory", "Memory"),
			LOCTEXT("Col_MemoryTip", "Bytes resident. This is a level, not work done, so there is no meaningful total across the range - Total shows the peak."),
			ENiagaraStatMetric::Memory, ENiagaraStatUnit::Bytes, bOverview),
		MakeColumn(TEXT("MemoryInstances"), LOCTEXT("Col_Instances", "Instances"),
			LOCTEXT("Col_InstancesTip", "Live instances, for context."),
			ENiagaraStatMetric::InstancesGT, ENiagaraStatUnit::Count, bOverview),
	};

	return Descs;
}

static const TArray<FNiagaraStatsTableDesc>& GetTableDescs()
{
	static const TArray<FNiagaraStatsTableDesc> Descs = MakeTableDescs();
	return Descs;
}

/** One system's values under the table's current aggregation mode. */
class SNiagaraStatsTableRow : public SMultiColumnTableRow<FNiagaraStatsRowPtr>
{
public:
	SLATE_BEGIN_ARGS(SNiagaraStatsTableRow) {}
		SLATE_ARGUMENT(FNiagaraStatsRowPtr, Row)
		SLATE_ARGUMENT(const FNiagaraStatsTableDesc*, Desc)
		SLATE_ARGUMENT(ENiagaraStatMode, Mode)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable)
	{
		Row = InArgs._Row;
		Desc = InArgs._Desc;
		Mode = InArgs._Mode;
		SMultiColumnTableRow::Construct(SMultiColumnTableRow::FArguments(), InOwnerTable);
	}

	virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& ColumnId) override
	{
		if (!Row.IsValid() || !Row->Stats.IsValid() || Desc == nullptr)
		{
			return SNullWidget::NullWidget;
		}

		const FMargin CellPad(4.f, 2.f);

		if (ColumnId == StatsColId_Rank)
		{
			return SNew(SBox).Padding(CellPad).HAlign(HAlign_Center)
				[
					SNew(STextBlock)
					.Text(FText::AsNumber(Row->Rank))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				];
		}
		if (ColumnId == StatsColId_System)
		{
			return SNew(SBox).Padding(CellPad)
				[
					SNew(STextBlock)
					.Text(FText::FromString(Row->Stats->SystemName))
					.ToolTipText(FText::FromString(Row->Stats->SystemName))
				];
		}

		const FNiagaraStatsColumnDesc* Column = Desc->Columns.FindByPredicate(
			[&ColumnId](const FNiagaraStatsColumnDesc& Candidate)
			{
				return Candidate.Id == ColumnId;
			});
		if (Column == nullptr)
		{
			return SNullWidget::NullWidget;
		}

		const double Value = Row->Stats->GetValue(Column->Metric, Mode);
		const bool bEmphasised = Column->Metric == Desc->SortMetric && Value > 0.0;
		return SNew(SBox).Padding(CellPad).HAlign(HAlign_Right)
			[
				SNew(STextBlock)
				.Text(FormatValue(Value, Column->Unit))
				.ToolTipText(Column->Tooltip)
				.ColorAndOpacity(bEmphasised ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
			];
	}

private:
	FNiagaraStatsRowPtr Row;
	const FNiagaraStatsTableDesc* Desc = nullptr;
	ENiagaraStatMode Mode = ENiagaraStatMode::Total;
};

void SNiagaraStatsTable::Construct(const FArguments& InArgs)
{
	Desc = InArgs._Desc;
	check(Desc != nullptr);

	SAssignNew(HeaderRow, SHeaderRow);
	RebuildColumns(CurrentMode, bDetailColumnsVisible);

	ChildSlot
	[
		SAssignNew(ListView, SListView<FNiagaraStatsRowPtr>)
		.ListItemsSource(&Rows)
		.HeaderRow(HeaderRow)
		.OnGenerateRow(this, &SNiagaraStatsTable::OnGenerateRow)
	];
}

void SNiagaraStatsTable::RebuildColumns(ENiagaraStatMode InMode, bool bShowDetail)
{
	if (!HeaderRow.IsValid())
	{
		return;
	}

	HeaderRow->ClearColumns();
	HeaderRow->AddColumn(SHeaderRow::Column(StatsColId_Rank)
		.DefaultLabel(LOCTEXT("Col_Rank", "#"))
		.FixedWidth(28.f)
		.HAlignHeader(HAlign_Center));
	HeaderRow->AddColumn(SHeaderRow::Column(StatsColId_System)
		.DefaultLabel(LOCTEXT("Col_SystemHeader", "System"))
		.FillWidth(1.f));

	for (const FNiagaraStatsColumnDesc& Column : Desc->Columns)
	{
		if (Column.bIsDetail && !bShowDetail)
		{
			continue;
		}
		const bool bIsSortColumn = Column.Metric == Desc->SortMetric;
		HeaderRow->AddColumn(SHeaderRow::Column(Column.Id)
			.DefaultLabel(bIsSortColumn ? MakeSortColumnLabel(Column.Metric, InMode, Column.Unit) : Column.Label)
			.DefaultTooltip(Column.Tooltip)
			.FixedWidth(bIsSortColumn ? 120.f : 95.f)
			.HAlignHeader(HAlign_Right)
			.HAlignCell(HAlign_Right));
	}
}

void SNiagaraStatsTable::Refresh(const TArray<FNiagaraSystemStatsPtr>& Systems, ENiagaraStatMode InMode, bool bShowDetail, int32 MaxRows)
{
	if (InMode != CurrentMode || bShowDetail != bDetailColumnsVisible)
	{
		RebuildColumns(InMode, bShowDetail);
	}
	CurrentMode = InMode;
	bDetailColumnsVisible = bShowDetail;

	const ENiagaraStatMetric SortMetric = Desc->SortMetric;
	TArray<FNiagaraSystemStatsPtr> Sorted = Systems;
	Sorted.Sort(
		[SortMetric, InMode](const FNiagaraSystemStatsPtr& Lhs, const FNiagaraSystemStatsPtr& Rhs)
		{
			return Lhs->GetValue(SortMetric, InMode) > Rhs->GetValue(SortMetric, InMode);
		});

	Rows.Reset();
	const int32 NumRows = FMath::Min(Sorted.Num(), MaxRows);
	for (int32 Index = 0; Index < NumRows; ++Index)
	{
		// Sorted descending, so the first zero means the rest are padding.
		if (Sorted[Index]->GetValue(SortMetric, InMode) <= 0.0)
		{
			break;
		}
		FNiagaraStatsRowPtr Row = MakeShared<FNiagaraStatsRow>();
		Row->Stats = Sorted[Index];
		Row->Rank = Index + 1;
		Rows.Add(MoveTemp(Row));
	}

	if (ListView.IsValid())
	{
		ListView->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SNiagaraStatsTable::OnGenerateRow(FNiagaraStatsRowPtr Item, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SNiagaraStatsTableRow, OwnerTable)
		.Row(Item)
		.Desc(Desc)
		.Mode(CurrentMode);
}

void SNiagaraRangeStatsView::Construct(const FArguments& InArgs)
{
	const TArray<FNiagaraStatsTableDesc>& TableDescs = GetTableDescs();
	Tables.SetNum(TableDescs.Num());

	TSharedRef<SScrollBox> Sections = SNew(SScrollBox);
	for (int32 Index = 0; Index < TableDescs.Num(); ++Index)
	{
		Sections->AddSlot()
		.Padding(0.f, Index == 0 ? 0.f : 4.f, 0.f, 0.f)
		[
			MakeStatsSection(TableDescs[Index], Index)
		];
	}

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
		.Padding(4.f, 0.f, 4.f, 4.f)
		[
			MakeOptionsBar()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SSeparator)
		]

		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			Sections
		]
	];

	TryBindToActiveSession();

	if (FModuleManager::Get().IsModuleLoaded("NiagaraInsights"))
	{
		FNiagaraInsightsModule& Module = FNiagaraInsightsModule::Get();
		Module.GetTimingViewExtender().OnSessionBegun.AddSP(this, &SNiagaraRangeStatsView::OnNiagaraTimingSessionBegun);
		Module.GetTimingViewExtender().OnSessionEnded.AddSP(this, &SNiagaraRangeStatsView::OnNiagaraTimingSessionEnded);
	}
}

SNiagaraRangeStatsView::~SNiagaraRangeStatsView()
{
	UnbindCurrentSession();

	if (FModuleManager::Get().IsModuleLoaded("NiagaraInsights"))
	{
		FNiagaraInsightsModule& Module = FNiagaraInsightsModule::Get();
		Module.GetTimingViewExtender().OnSessionBegun.RemoveAll(this);
		Module.GetTimingViewExtender().OnSessionEnded.RemoveAll(this);
	}
}

TSharedRef<SWidget> SNiagaraRangeStatsView::MakeRangeHeaderBar()
{
	return SNew(SHorizontalBox)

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
			SAssignNew(FrameCountWidget, STextBlock)
			.Text(LOCTEXT("NoSession", "No active Niagara session"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
}

TSharedRef<SWidget> SNiagaraRangeStatsView::MakeOptionsBar()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SSegmentedControl<ENiagaraStatMode>)
			.Value(this, &SNiagaraRangeStatsView::GetMode)
			.OnValueChanged(this, &SNiagaraRangeStatsView::SetMode)

			+ SSegmentedControl<ENiagaraStatMode>::Slot(ENiagaraStatMode::Total)
				.Text(LOCTEXT("Mode_Total", "Total"))
				.ToolTip(LOCTEXT("Mode_TotalTip", "Summed over every frame in the range. Memory has no meaningful sum, so its column shows the peak instead."))

			+ SSegmentedControl<ENiagaraStatMode>::Slot(ENiagaraStatMode::AveragePerFrame)
				.Text(LOCTEXT("Mode_Average", "Avg / Frame"))
				.ToolTip(LOCTEXT("Mode_AverageTip", "Averaged over the frames each system was present in, not over the whole range, so a system that only lived for a second still ranks on what it cost while it was alive."))

			+ SSegmentedControl<ENiagaraStatMode>::Slot(ENiagaraStatMode::PeakFrame)
				.Text(LOCTEXT("Mode_Peak", "Peak Frame"))
				.ToolTip(LOCTEXT("Mode_PeakTip", "Worst single frame in the range. This is the hitch signal."))
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(16.f, 0.f, 0.f, 0.f)
		[
			SNew(SCheckBox)
			.IsChecked(this, &SNiagaraRangeStatsView::GetShowDetailState)
			.OnCheckStateChanged(this, &SNiagaraRangeStatsView::OnShowDetailChanged)
			.ToolTipText(LOCTEXT("ShowDetailTip", "Break the game thread and render thread costs down into their individual parts."))
			[
				SNew(STextBlock)
				.Text(LOCTEXT("ShowDetail", "Detailed costs"))
			]
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(16.f, 0.f, 4.f, 0.f)
		[
			SNew(STextBlock)
			.Text(LOCTEXT("RowsLabel", "Rows"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		[
			SNew(SSegmentedControl<int32>)
			.Value(this, &SNiagaraRangeStatsView::GetMaxRows)
			.OnValueChanged(this, &SNiagaraRangeStatsView::SetMaxRows)

			+ SSegmentedControl<int32>::Slot(5).Text(LOCTEXT("Rows_5", "5"))
			+ SSegmentedControl<int32>::Slot(10).Text(LOCTEXT("Rows_10", "10"))
			+ SSegmentedControl<int32>::Slot(25).Text(LOCTEXT("Rows_25", "25"))
			+ SSegmentedControl<int32>::Slot(MAX_int32).Text(LOCTEXT("Rows_All", "All"))
		];
}

TSharedRef<SWidget> SNiagaraRangeStatsView::MakeStatsSection(const FNiagaraStatsTableDesc& TableDesc, int32 TableIndex)
{
	// Safe to hold by pointer: TableDesc lives in the static description array.
	TSharedRef<SNiagaraStatsTable> Table = SNew(SNiagaraStatsTable).Desc(&TableDesc);
	Tables[TableIndex] = Table;

	return SNew(SExpandableArea)
		.InitiallyCollapsed(false)
		.HeaderContent()
		[
			SNew(SBorder)
			.BorderBackgroundColor(TableDesc.HeaderColor)
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(STextBlock)
				.Text(TableDesc.Title)
				.ColorAndOpacity(FLinearColor::White)
			]
		]
		.BodyContent()
		[
			Table
		];
}

void SNiagaraRangeStatsView::SetMode(ENiagaraStatMode InMode)
{
	Mode = InMode;
	RefreshTables();
}

void SNiagaraRangeStatsView::SetMaxRows(int32 InMaxRows)
{
	MaxRows = InMaxRows;
	RefreshTables();
}

ECheckBoxState SNiagaraRangeStatsView::GetShowDetailState() const
{
	return bShowDetail ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraRangeStatsView::OnShowDetailChanged(ECheckBoxState NewState)
{
	bShowDetail = NewState == ECheckBoxState::Checked;
	RefreshTables();
}

void SNiagaraRangeStatsView::TryBindToActiveSession()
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
		RangeChangedHandle = Session->OnRangeChanged.AddSP(this, &SNiagaraRangeStatsView::OnTimingRangeChanged);
		RefreshFromSession(*Session);
	}
}

void SNiagaraRangeStatsView::RefreshFromSession(const FNiagaraTimingViewSession& Session)
{
	// The tab is usually summoned after the range was picked, so adopt whatever is already selected.
	const double StartTime = Session.GetSelectionStartTime();
	const double EndTime = Session.GetSelectionEndTime();
	if (EndTime > StartTime)
	{
		RebuildStats(StartTime, EndTime);
	}
	else
	{
		ClearStats();
	}
}

void SNiagaraRangeStatsView::ClearStats()
{
	Systems.Reset();
	NumFramesGT = 0;
	NumFramesRT = 0;
	if (RangeTextWidget.IsValid())
	{
		RangeTextWidget->SetText(LOCTEXT("NoRange", "No range selected"));
	}
	if (FrameCountWidget.IsValid())
	{
		FrameCountWidget->SetText(LOCTEXT("NoSession", "No active Niagara session"));
	}
	RefreshTables();
}

void SNiagaraRangeStatsView::OnNiagaraTimingSessionBegun(FNiagaraTimingViewSession& Session)
{
	if (&Session == BoundSession)
	{
		return;
	}
	UnbindCurrentSession();

	BoundSession = &Session;
	RangeChangedHandle = Session.OnRangeChanged.AddSP(this, &SNiagaraRangeStatsView::OnTimingRangeChanged);
	RefreshFromSession(Session);
}

void SNiagaraRangeStatsView::OnNiagaraTimingSessionEnded(FNiagaraTimingViewSession& Session)
{
	if (&Session == BoundSession)
	{
		UnbindCurrentSession();
		// Rows outlive the trace they came from otherwise, and would be read as belonging to the next one.
		ClearStats();
	}
}

void SNiagaraRangeStatsView::UnbindCurrentSession()
{
	if (BoundSession)
	{
		BoundSession->OnRangeChanged.Remove(RangeChangedHandle);
		BoundSession = nullptr;
	}
	RangeChangedHandle.Reset();
}

void SNiagaraRangeStatsView::OnTimingRangeChanged(double StartTime, double EndTime)
{
	RebuildStats(StartTime, EndTime);
}

void SNiagaraRangeStatsView::RebuildStats(double StartTime, double EndTime)
{
	Systems.Reset();
	NumFramesGT = 0;
	NumFramesRT = 0;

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

	if (AnalysisSession.IsValid())
	{
		FNiagaraRangeStats Stats = BuildRangeStats(*AnalysisSession, StartTime, EndTime);
		NumFramesGT = Stats.NumFramesGT;
		NumFramesRT = Stats.NumFramesRT;
		Systems.Reserve(Stats.Systems.Num());
		for (FNiagaraSystemStats& System : Stats.Systems)
		{
			Systems.Add(MakeShared<FNiagaraSystemStats>(MoveTemp(System)));
		}
	}

	if (FrameCountWidget.IsValid())
	{
		// An empty table means no data or no session, so say which.
		if (!AnalysisSession.IsValid())
		{
			FrameCountWidget->SetText(LOCTEXT("NoSession", "No active Niagara session"));
		}
		else if (NumFramesGT == 0 && NumFramesRT == 0)
		{
			FrameCountWidget->SetText(LOCTEXT("NoFrames",
				"No Niagara performance frames in this range - if the whole trace is empty, the Niagara trace channel was not enabled"));
		}
		else
		{
			FrameCountWidget->SetText(FText::FromString(FString::Printf(
				TEXT("%d GT frames, %d RT frames  |  %d systems"), NumFramesGT, NumFramesRT, Systems.Num())));
		}
	}

	RefreshTables();
}

void SNiagaraRangeStatsView::RefreshTables()
{
	for (TSharedPtr<SNiagaraStatsTable>& Table : Tables)
	{
		if (Table.IsValid())
		{
			Table->Refresh(Systems, Mode, bShowDetail, MaxRows);
		}
	}
}

} // namespace UE::NiagaraInsights

#undef LOCTEXT_NAMESPACE
