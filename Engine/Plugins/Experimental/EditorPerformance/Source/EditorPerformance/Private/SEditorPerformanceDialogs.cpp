// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SEditorPerformanceDialogs.h"
#include "Algo/Sort.h"
#include "Framework/Application/SlateApplication.h"
#include "Internationalization/FastDecimalFormat.h"
#include "Math/BasicMathExpressionEvaluator.h"
#include "Math/UnitConversion.h"
#include "Misc/ExpressionParser.h"
#include "Styling/StyleColors.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SGridPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "EditorPerformanceModule.h"
#include "HAL/PlatformMemory.h"
#include "SKPIHistoryGraph.h"
#include "Modules/ModuleManager.h"
#include "IDocumentation.h"
#include "ISettingsModule.h"
#include "Editor/EditorPerformanceSettings.h"
#include "SEnumCombo.h"
#include "ToolMenus.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(SEditorPerformanceDialogs)

#define LOCTEXT_NAMESPACE "EditorPerformance"


const TCHAR* SEditorPerformanceReportDialog::SettingsMenuName = TEXT("EditorPerfSettings");

SEditorPerformanceReportDialog::~SEditorPerformanceReportDialog()
{
	if (UToolMenus* ToolMenus = UToolMenus::Get())
	{
		ToolMenus->RemoveMenu(SettingsMenuName);
	}
}

void SEditorPerformanceReportDialog::Construct(const FArguments& InArgs)
{
	const float RowMargin = 0.0f;
	const float TitleMargin = 10.0f;
	const float ColumnMargin = 10.0f;
	const FMargin DefaultMarginFirstColumn(ColumnMargin, RowMargin);
	const FSlateColor TitleColor = FStyleColors::AccentWhite;

	FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

	this->ChildSlot
	[
		SNew(SScrollBox)
		.Orientation(Orient_Vertical)
		+ SScrollBox::Slot()
		.HAlign(HAlign_Fill)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.Padding(0, 5, 0, 0)
			.AutoHeight()
			[
				SNew(SBox)
				[
					SNew(STextBlock)
					.Margin(FMargin(TitleMargin, TitleMargin, TitleMargin, 0.f))
					.ColorAndOpacity(TitleColor)
					.Justification(ETextJustify::Left)
					.Text_Lambda([this, &EditorPerfModule]
						{ 
							return FText::Format(LOCTEXT("Profile", "Profile: {0}"), FText::FromString(*EditorPerfModule.GetKPIProfileName())); 
						}
					)
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.f)
			.Expose(KPIGridSlot)
			[
				GetKPIGridPanel()
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0, 5, 0, 0)
			.Expose(HintGridSlot)
			[
				GetHintGridPanel()
			]
		]
	];

	EditorPerfModule.GetKPIRegistry().GetOnKPIEnabledChanged().AddSP(this, &SEditorPerformanceReportDialog::OnKPIEnabledChanged);
}

void SEditorPerformanceReportDialog::OnKPIEnabledChanged(FGuid Id)
{
	// bShowWarningsOnly lists only the KPIs in a bad state, so in that case, we only refresh the grid when this KPI is in such a state
	const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
	if (EditorPerformanceSettings && EditorPerformanceSettings->bShowWarningsOnly)
	{
		FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

		FKPIValue KPIValue;
		if (EditorPerfModule.GetKPIRegistry().GetKPIValue(Id, KPIValue) && KPIValue.State != FKPIValue::Bad)
		{
			return;
		}
	}

	if (!RebuildTimer.IsValid())
	{
		RebuildTimer = RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateSP(this, &SEditorPerformanceReportDialog::RebuildGridPanels));
	}
}

EActiveTimerReturnType SEditorPerformanceReportDialog::RebuildGridPanels(double InCurrentTime, float InDeltaTime)
{
	RebuildTimer.Reset();

	UpdateGridPanels(InCurrentTime, InDeltaTime);

	return EActiveTimerReturnType::Stop;
}

EActiveTimerReturnType SEditorPerformanceReportDialog::UpdateGridPanels(double InCurrentTime, float InDeltaTime)
{
	(*KPIGridSlot)
	[
		GetKPIGridPanel()
	];

	(*HintGridSlot)
	[
		GetHintGridPanel()
	];

	SlatePrepass(GetPrepassLayoutScaleMultiplier());

	return EActiveTimerReturnType::Continue;
}

TSharedRef<SWidget> SEditorPerformanceReportDialog::GetHintGridPanel()
{
	FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

	int32 NumHints = 0;

	TArray<FKPIHint> KPIHints;

	const FKPIValues& KPIValues = EditorPerfModule.GetKPIRegistry().GetKPIValues();

	for (FKPIValues::TConstIterator It(KPIValues); It; ++It)
	{
		const FKPIValue& KPIValue = It->Value;

		FKPIHint KPIHint;

		if (KPIValue.GetState() == FKPIValue::Bad && EditorPerfModule.GetKPIRegistry().GetKPIHint(KPIValue.Id, KPIHint))
		{
			KPIHints.Emplace(KPIHint);
		}
	}

	TSharedRef<SGridPanel> Panel =
		SNew(SGridPanel);

	const float RowMargin = 0.0f;
	const float ColumnMargin = 10.0f;
	const FSlateColor TitleColor = FStyleColors::AccentWhite;
	const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 10);

	const FMargin TitleMargin(0.0f, 10.0f, ColumnMargin, 10.0f);
	const FMargin TitleMarginFirstColumn(ColumnMargin, 10.0f);
	const FMargin DefaultMargin(0.0f, RowMargin, ColumnMargin, RowMargin);
	const FMargin DefaultMarginFirstColumn(ColumnMargin, RowMargin);

	int32 Row = 0;

	if (KPIHints.Num()>0)
	{
		CurrentHintIndex = CurrentHintIndex % KPIHints.Num();

		const FKPIHint& KPIHint = KPIHints[CurrentHintIndex];

		FKPIValue KPIValue;

		if (EditorPerfModule.GetKPIRegistry().GetKPIValue(KPIHint.Id, KPIValue) == true)
		{
			Panel->AddSlot(0, Row)
				.HAlign(HAlign_Left)
				[
					SNew(STextBlock)
						.Margin(TitleMarginFirstColumn)
						.ColorAndOpacity(TitleColor)
						.Font(TitleFont)
						.Justification(ETextJustify::Left)
						.Text(LOCTEXT("HintsTitle", "Hints"))
				];

			Row++;

			Panel->AddSlot(0, Row)
				.HAlign(HAlign_Left)
				[
					SNew(STextBlock)
						.Margin(TitleMarginFirstColumn)
						.ColorAndOpacity(EStyleColor::Foreground)
						.Font(TitleFont)
						.Text(FText::Format(LOCTEXT("KPICategoryAndName", "{0} {1}"), KPIValue.DisplayCategory, KPIValue.DisplayName))
				];

			Row++;

			Panel->AddSlot(0, Row)
				.HAlign(HAlign_Left)
				[
					SNew(STextBlock)
						.AutoWrapText(true)
						.Margin(DefaultMarginFirstColumn)
						.ColorAndOpacity(EStyleColor::Foreground)
						.Justification(ETextJustify::Left)
						.Text(KPIHint.Message)
				];

			Row++;

			if (!KPIHint.DocumentationLink.IsEmpty())
			{
				Panel->AddSlot(0, Row)
					.HAlign(HAlign_Left)
					.Padding(FMargin(10.0f, 10.0f))
					[
						SNew(SHyperlink)
							.Text(LOCTEXT("HintLinkName", "Further Help & Documentation"))
							.ToolTipText(FText::FromString(*KPIHint.DocumentationLink))
							.OnNavigate_Lambda([KPIHint]() { IDocumentation::Get()->Open(KPIHint.DocumentationLink); })
					];

				Row++;
			}

			if (KPIHints.Num() > 1)
			{
				Panel->AddSlot(0, Row)
					.HAlign(HAlign_Left)
					.Padding(FMargin(10.0f, 10.0f))
					[
						SNew(SButton)
							.Text(LOCTEXT("NextHintName", "Next Hint"))
							.OnClicked_Lambda([this]()
								{
									CurrentHintIndex++;
									UpdateGridPanels(0.0f, 0.0f);
									return FReply::Handled();
								})
					];

				Row++;
			}
		}
	}

	return Panel;
}

TSharedRef<SWidget> CreateGridSlotHeaderWidget(FText SlotText, FMargin Margin, ETextJustify::Type TextJustify = ETextJustify::Left, EVisibility SeparatorVisibility = EVisibility::Visible)
{
	return SNew(SBorder)
	.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
	.BorderBackgroundColor(EStyleColor::Header)
	.Padding(2.f, 0.f)
	[
		SNew(SBox)
		.MinDesiredHeight(24.f)
		[
			SNew(SHorizontalBox)
			+SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.FillWidth(1.f)
			[
				SNew(STextBlock)
				.Margin(Margin)
				.ColorAndOpacity(EStyleColor::Foreground)
				.Text(SlotText)
				.Justification(TextJustify)
			]
			+SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SSeparator)
				.Thickness(1.f)
				.Orientation(Orient_Vertical)
				.Visibility(SeparatorVisibility)
			]
		]
	];
}

TSharedRef<SWidget> CreateGridSlotWidget(TAttribute<FText> SlotText, FMargin Margin, ETextJustify::Type TextJustify = ETextJustify::Left, FSlateColor BackgroundColor = EStyleColor::Background)
{
	return SNew(SBorder)
	.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
	.BorderBackgroundColor(BackgroundColor)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("NoBorder"))
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Margin(Margin)
			.ColorAndOpacity(EStyleColor::Foreground)
			.Text(SlotText)
			.Justification(TextJustify)
		]
	];
}

namespace UE::EditorPerformance::Private
{
	FSlateColor GetKPIRowBackgroundColor(int32 RowIndex)
	{
		const FTableRowStyle& RowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.AlternatingRow");
		return (RowIndex % 2 == 0 ? RowStyle.EvenRowBackgroundBrush : RowStyle.OddRowBackgroundBrush).TintColor;
	}

	/** One line of a KPI history graph. */
	struct FKPIGraphLine
	{
		/** Path of the KPI drawn by the line. */
		FName KPIPath;
		FText Label;
		FSlateColor Color;
		bool bFilled = false;
	};

	/** How a KPI is graphed together with other KPIs. A KPI without a layout is graphed alone. */
	struct FKPIGraphLayout
	{
		/** The first line is the KPI the graph belongs to. */
		TArray<FKPIGraphLine> Lines;

		/** KPI whose values shade the background, through GetBand. */
		FName BandsKPIPath;
		TFunction<TOptional<FKPIHistoryGraphBand>(float)> GetBand;

		/** Fixed top of the vertical axis. It scales to the data when unset. */
		TOptional<float> MaxValue;

		/** Shown while the KPI has no value in the graph, {0} being the duration of the graph. */
		FText EmptyTextFormat;
	};

	const TArray<FKPIGraphLayout>& GetKPIGraphLayouts()
	{
		static const TArray<FKPIGraphLayout> Layouts = []()
		{
			TArray<FKPIGraphLayout> Result;

			FKPIGraphLayout& AvailableMemory = Result.AddDefaulted_GetRef();
			AvailableMemory.Lines.Add({ TEXT("Memory_Available_Memory"), LOCTEXT("AvailableMemorySeries", "Available"), FStyleColors::AccentBlue, true });
			AvailableMemory.BandsKPIPath = TEXT("Memory_Memory_Pressure");
			AvailableMemory.GetBand = [](float Value) -> TOptional<FKPIHistoryGraphBand>
			{
				switch (static_cast<FGenericPlatformMemoryStats::EMemoryPressureStatus>(FMath::RoundToInt(Value)))
				{
				case FGenericPlatformMemoryStats::EMemoryPressureStatus::Critical:
					return FKPIHistoryGraphBand{ FStyleColors::Error.GetSpecifiedColor().CopyWithNewOpacity(0.2f), LOCTEXT("MemoryPressureCriticalBand", "Memory pressure: Critical") };
				case FGenericPlatformMemoryStats::EMemoryPressureStatus::Warning:
					return FKPIHistoryGraphBand{ FStyleColors::Warning.GetSpecifiedColor().CopyWithNewOpacity(0.15f), LOCTEXT("MemoryPressureWarningBand", "Memory pressure: Warning") };
				default:
					return TOptional<FKPIHistoryGraphBand>();
				}
			};
			AvailableMemory.MaxValue = FMath::Max(static_cast<float>(static_cast<double>(FPlatformMemory::GetConstants().TotalPhysical) / (1024.0 * 1024.0 * 1024.0)), 1.0f);

			FKPIGraphLayout& EditorMemory = Result.AddDefaulted_GetRef();
			EditorMemory.Lines.Add({ TEXT("Memory_Editor_Memory"), LOCTEXT("EditorWorkingSetSeries", "Working set"), FStyleColors::AccentPurple, true });
			EditorMemory.Lines.Add({ TEXT("Memory_Editor_Committed_Memory"), LOCTEXT("EditorCommittedMemorySeries", "Committed"), FStyleColors::AccentPink, false });
			EditorMemory.BandsKPIPath = TEXT("Editor_Idle");
			EditorMemory.GetBand = [](float Value) -> TOptional<FKPIHistoryGraphBand>
			{
				if (Value >= 0.5f)
				{
					return FKPIHistoryGraphBand{ FStyleColors::AccentGreen.GetSpecifiedColor().CopyWithNewOpacity(0.12f), LOCTEXT("EditorIdleBand", "Idle") };
				}
				return TOptional<FKPIHistoryGraphBand>();
			};

			FKPIGraphLayout& EditorHitchRate = Result.AddDefaulted_GetRef();
			EditorHitchRate.Lines.Add({ TEXT("Editor_Hitch_Rate"), LOCTEXT("HitchRateSeries", "Hitch rate"), FStyleColors::AccentOrange, true });
			EditorHitchRate.Lines.Add({ TEXT("Editor_Stall_Rate"), LOCTEXT("StallRateSeries", "Stall rate"), FStyleColors::AccentPurple, false });

			FKPIGraphLayout& PIEHitchRate = Result.AddDefaulted_GetRef();
			PIEHitchRate.Lines.Add({ TEXT("PIE_Hitch_Rate"), LOCTEXT("HitchRateSeries", "Hitch rate"), FStyleColors::AccentOrange, true });
			PIEHitchRate.Lines.Add({ TEXT("PIE_Stall_Rate"), LOCTEXT("StallRateSeries", "Stall rate"), FStyleColors::AccentPurple, false });
			PIEHitchRate.EmptyTextFormat = LOCTEXT("PIEHitchRateEmpty", "No PIE session in the last {0}");

			return Result;
		}();
		return Layouts;
	}

	const FKPIGraphLayout* FindKPIGraphLayout(FName KPIPath)
	{
		return GetKPIGraphLayouts().FindByPredicate([KPIPath](const FKPIGraphLayout& Layout) { return Layout.Lines[0].KPIPath == KPIPath; });
	}

	/** Whether a KPI is drawn in the graph of another KPI. */
	bool IsKPIGraphedWithAnother(FName KPIPath)
	{
		for (const FKPIGraphLayout& Layout : GetKPIGraphLayouts())
		{
			if (Layout.BandsKPIPath == KPIPath)
			{
				return true;
			}
			for (int32 LineIndex = 1; LineIndex < Layout.Lines.Num(); ++LineIndex)
			{
				if (Layout.Lines[LineIndex].KPIPath == KPIPath)
				{
					return true;
				}
			}
		}
		return false;
	}

	/** Seconds shown by the graphs zoomed in or out, by KPI path, kept for the session. */
	TMap<FName, float>& GetKPIGraphWindows()
	{
		static TMap<FName, float> WindowSeconds;
		return WindowSeconds;
	}

	TSharedPtr<const FKPIHistory> FindKPIHistory(const FKPIRegistry& KPIRegistry, FName KPIPath)
	{
		for (FKPIValues::TConstIterator It(KPIRegistry.GetKPIValues()); It; ++It)
		{
			if (It->Value.Path == KPIPath)
			{
				return It->Value.GetHistory();
			}
		}
		return TSharedPtr<const FKPIHistory>();
	}

	bool HasKPIHistoryGraph(const FKPIValue& KPIValue)
	{
		return KPIValue.GetHistory().IsValid() && !IsKPIGraphedWithAnother(KPIValue.Path);
	}

	FText FormatAxisNumber(const FText& Format, float Value)
	{
		static const FNumberFormattingOptions Options = FNumberFormattingOptions().SetMaximumFractionalDigits(1);
		return FText::Format(Format, FText::AsNumber(Value, &Options));
	}

	/** Short vertical axis label for a value of a KPI display type. */
	FText FormatAxisValue(float Value, FKPIValue::EDisplayType DisplayType)
	{
		switch (DisplayType)
		{
		case FKPIValue::Bytes:
			return FormatAxisNumber(LOCTEXT("BytesAxisLabel", "{0} B"), Value);
		case FKPIValue::MegaBytes:
			return FormatAxisNumber(LOCTEXT("MegaBytesAxisLabel", "{0} MB"), Value);
		case FKPIValue::GigaBytes:
			return FormatAxisNumber(LOCTEXT("GigaBytesAxisLabel", "{0} GB"), Value);
		case FKPIValue::Percent:
			return FormatAxisNumber(LOCTEXT("PercentAxisLabel", "{0}%"), Value);
		case FKPIValue::Seconds:
		case FKPIValue::Minutes:
			return FormatAxisNumber(LOCTEXT("SecondsAxisLabel", "{0}s"), Value);
		case FKPIValue::Milliseconds:
			return FormatAxisNumber(LOCTEXT("MillisecondsAxisLabel", "{0} ms"), Value);
		case FKPIValue::MegaBitsPerSecond:
			return FormatAxisNumber(LOCTEXT("MegaBitsPerSecondAxisLabel", "{0} Mb/s"), Value);
		default:
			return FormatAxisNumber(FText::FromString(TEXT("{0}")), Value);
		}
	}

	TSharedRef<SWidget> CreateKPIHistoryGraph(const FKPIRegistry& KPIRegistry, const FKPIValue& KPIValue)
	{
		// Only called for the KPIs with a history graph
		const TSharedRef<const FKPIHistory> History = KPIValue.GetHistory().ToSharedRef();
		const FKPIValue::EDisplayType DisplayType = KPIValue.DisplayType;
		const FKPIValue::FGetCustomDisplayValue CustomDisplayValueGetter = KPIValue.CustomDisplayValueGetter;
		const FGuid KPIId = KPIValue.Id;
		const FKPIRegistry* KPIRegistryPtr = &KPIRegistry;

		// Shows the last 10 minutes. A longer history can be zoomed, from a minute to the whole history
		const FName KPIPath = KPIValue.Path;
		const float WholeWindowSeconds = float(History->GetCapacity()) * History->GetSampleIntervalSeconds();
		const float DefaultWindowSeconds = FMath::Min(600.0f, WholeWindowSeconds);
		const float MinWindowSeconds = FMath::Min(60.0f, DefaultWindowSeconds);
		const bool bCanZoom = WholeWindowSeconds > DefaultWindowSeconds;
		auto GetWindowSeconds = [KPIPath, DefaultWindowSeconds]()
		{
			const float* WindowSeconds = GetKPIGraphWindows().Find(KPIPath);
			return WindowSeconds ? *WindowSeconds : DefaultWindowSeconds;
		};
		auto SetWindowSeconds = [KPIPath, MinWindowSeconds, WholeWindowSeconds](float WindowSeconds)
		{
			GetKPIGraphWindows().Add(KPIPath, FMath::Clamp(WindowSeconds, MinWindowSeconds, WholeWindowSeconds));
		};

		SKPIHistoryGraph::FArguments GraphArgs;
		GraphArgs
			.WindowSeconds_Lambda(GetWindowSeconds)
			.ExpectedIntervalSeconds(History->GetSampleIntervalSeconds())
			.MinAutoMaxValue(DisplayType == FKPIValue::Percent ? 10.0f : 1.0f)
			.Threshold(TAttribute<TOptional<float>>::CreateLambda([KPIRegistryPtr, KPIId]() -> TOptional<float>
				{
					FKPIValue Value;
					if (KPIRegistryPtr->GetKPIValue(KPIId, Value) && Value.bEnabled)
					{
						return Value.ThresholdValue;
					}
					return TOptional<float>();
				}))
			.FormatAxisValue([DisplayType](float Value) { return FormatAxisValue(Value, DisplayType); })
			.FormatValue([DisplayType, CustomDisplayValueGetter](float Value) { return FText::FromString(FKPIValue::GetValueAsString(Value, DisplayType, CustomDisplayValueGetter)); });

		const FKPIGraphLayout* Layout = FindKPIGraphLayout(KPIValue.Path);
		const FText EmptyTextFormat = Layout && !Layout->EmptyTextFormat.IsEmpty() ? Layout->EmptyTextFormat : LOCTEXT("KPIHistoryEmpty", "Not measured in the last {0}");
		GraphArgs.EmptyText_Lambda([EmptyTextFormat, GetWindowSeconds]() { return FText::Format(EmptyTextFormat, SKPIHistoryGraph::FormatDuration(GetWindowSeconds())); });

		TArray<FKPIHistoryGraphSeries> Series;
		if (Layout)
		{
			for (const FKPIGraphLine& Line : Layout->Lines)
			{
				// Leaves out the KPIs without a history, e.g. the stall rates without the experimental features
				const TSharedPtr<const FKPIHistory> LineHistory = Line.KPIPath == KPIValue.Path ? History : FindKPIHistory(KPIRegistry, Line.KPIPath);
				if (LineHistory.IsValid())
				{
					Series.Add({ Line.Label, Line.Color, Line.bFilled, LineHistory });
				}
			}

			if (!Layout->BandsKPIPath.IsNone() && Layout->GetBand)
			{
				GraphArgs.Bands(FKPIHistoryGraphBands{ FindKPIHistory(KPIRegistry, Layout->BandsKPIPath), Layout->GetBand });
			}

			if (Layout->MaxValue.IsSet())
			{
				GraphArgs.MaxValue(Layout->MaxValue);
			}
		}
		else
		{
			Series.Add({ KPIValue.DisplayName, FStyleColors::AccentBlue, true, History });
		}

		if (bCanZoom)
		{
			GraphArgs.OnZoom_Lambda([GetWindowSeconds, SetWindowSeconds](float WheelDelta)
			{
				SetWindowSeconds(GetWindowSeconds() * FMath::Pow(0.8f, WheelDelta));
			});
		}

		GraphArgs.Series(MoveTemp(Series));
		const TSharedRef<SKPIHistoryGraph> Graph = SArgumentNew(GraphArgs, SKPIHistoryGraph);

		const TSharedRef<SWidget> GraphBox = SNew(SBox)
			.HeightOverride(120.f)
			[
				Graph
			];

		if (!bCanZoom)
		{
			return GraphBox;
		}

		// Presets of how far back the graph goes, up to the whole history
		const TWeakPtr<SKPIHistoryGraph> WeakGraph = Graph;
		// Same font as the axis labels of the graph
		static const FTextBlockStyle ZoomTextStyle = FTextBlockStyle(FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallButtonText"))
			.SetFont(FCoreStyle::GetDefaultFontStyle("Regular", 8));
		TSharedRef<SSegmentedControl<int32>> ZoomControl = SNew(SSegmentedControl<int32>)
			.TextStyle(&ZoomTextStyle)
			.UniformPadding(FMargin(6.f, 1.f))
			.ToolTipText(LOCTEXT("KPIHistoryZoomToolTip", "How far back the graph goes. Ctrl+mouse wheel over the graph zooms in finer steps."))
			.Value_Lambda([GetWindowSeconds]() { return FMath::RoundToInt(GetWindowSeconds()); })
			.OnValueChanged_Lambda([SetWindowSeconds, WeakGraph](int32 WindowSeconds)
			{
				SetWindowSeconds(static_cast<float>(WindowSeconds));
				if (TSharedPtr<SKPIHistoryGraph> PinnedGraph = WeakGraph.Pin())
				{
					PinnedGraph->Invalidate(EInvalidateWidgetReason::Paint);
				}
			});
		for (const int32 PresetSeconds : { 60, 600, 3600, 4 * 3600 })
		{
			if (static_cast<float>(PresetSeconds) >= MinWindowSeconds && static_cast<float>(PresetSeconds) <= WholeWindowSeconds)
			{
				ZoomControl->AddSlot(PresetSeconds)
					.Text(SKPIHistoryGraph::FormatDuration(PresetSeconds));
			}
		}

		return SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.Padding(0.f, 0.f, 0.f, 4.f)
			[
				ZoomControl
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				GraphBox
			];
	}
}

TSharedRef<SWidget> SEditorPerformanceReportDialog::GetKPIGridPanel()
{
	enum EGridColumns
	{
		GridColumns_Name,
		GridColumns_CurrentValue,
		GridColumns_ExpectedValue,
		GridColumns_Failures,
		GridColumns_WarningIcon,
		GridColumns_Notify,
		GridColumns_Fill,

		GridColumns_Count
	};

	TSharedRef<SGridPanel> Panel =
		SNew(SGridPanel)
		.FillColumn(GridColumns_Fill, 1.f);

	const float RowMargin = 0.0f;
	const float ColumnMargin = 10.0f;

	const FMargin TitleMargin(ColumnMargin, 10.0f);
	const FMargin DefaultMargin(ColumnMargin, RowMargin);

	const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
	FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

	const bool bEnableNotifications = EditorPerformanceSettings && EditorPerformanceSettings->bEnableNotifications;
	const bool bShowWarningsOnly = EditorPerformanceSettings && EditorPerformanceSettings->bShowWarningsOnly;
	
	
	int32 Row = 0;

	Panel->AddSlot(GridColumns_Name, Row)
	.HAlign(HAlign_Fill)
	.ColumnSpan(GridColumns_Count)
	[
		SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(TitleMargin)
		[
			SNew(SSegmentedControl<EEditorPerformanceFilterOptions>)
			.Value(EditorPerformanceSettings->bShowWarningsOnly ? EEditorPerformanceFilterOptions::WarningsOnly : EEditorPerformanceFilterOptions::ShowAll)
			.OnValueChanged_Lambda([this](EEditorPerformanceFilterOptions OptionValue)
			{
				UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

				if (EditorPerformanceSettings)
				{
					EditorPerformanceSettings->bShowWarningsOnly = (OptionValue == EEditorPerformanceFilterOptions::WarningsOnly);
					EditorPerformanceSettings->PostEditChange();
					EditorPerformanceSettings->SaveConfig();
				}

				UpdateGridPanels(0.0f, 0.0f);
			})

			+ SSegmentedControl<EEditorPerformanceFilterOptions>::Slot(EEditorPerformanceFilterOptions::ShowAll)
			.Text(LOCTEXT("ShowAll", "Show All"))

			+ SSegmentedControl<EEditorPerformanceFilterOptions>::Slot(EEditorPerformanceFilterOptions::WarningsOnly)
			.Text(LOCTEXT("Warnings Only", "Warnings Only"))
		]
		+SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.FillWidth(1.f)
		.Padding(TitleMargin)
		[
			SNew(SComboButton)
			.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButtonWithIcon")
			.HasDownArrow(false)
			.OnGetMenuContent( this, &SEditorPerformanceReportDialog::CreateSettingsMenuWidget )
			.ButtonContent()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Settings"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]
	];

	Row++;

	TMap<FName, TArray<FKPIValue>> SortedKPIValues;

	for (FKPIValues::TConstIterator It(EditorPerfModule.GetKPIRegistry().GetKPIValues()); It; ++It)
	{
		const FKPIValue& KPIValue = It->Value;

		if (!KPIValue.bEnabled)
		{
			continue;
		}

		if (bShowWarningsOnly && KPIValue.GetState() != FKPIValue::Bad )
		{
			continue;
		}

		if (SortedKPIValues.Find(KPIValue.Category)!=nullptr)
		{
			SortedKPIValues[KPIValue.Category].Emplace(KPIValue);
		}
		else
		{
			TArray<FKPIValue> KPIArray;
			KPIArray.Emplace(KPIValue);
			SortedKPIValues.Emplace(KPIValue.Category, KPIArray);
		}
	}

	for (TMap<FName, TArray<FKPIValue>>::TConstIterator It(SortedKPIValues); It; ++It)
	{
		const TArray<FKPIValue>& KPIValues = It->Value;

		FText CategoryText;

		if (KPIValues.Num() > 0)
		{
			CategoryText = KPIValues[0].DisplayCategory;
		}

		int32 NameColumnSpan = Row == 1 ? 1 : GridColumns_Count;
		EVisibility NameSeparatorVisibility = NameColumnSpan == 1 ? EVisibility::Visible : EVisibility::Hidden;

		// Render the category name
		Panel->AddSlot(GridColumns_Name, Row)
		.HAlign(HAlign_Fill)
		.ColumnSpan(NameColumnSpan)
		[
			CreateGridSlotHeaderWidget(CategoryText, DefaultMargin, ETextJustify::Left, NameSeparatorVisibility)
		];

		if (NameColumnSpan == 1)
		{
			Panel->AddSlot(GridColumns_CurrentValue, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				CreateGridSlotHeaderWidget(LOCTEXT("CurrentValueColumn", "Current"), DefaultMargin)
			];

			Panel->AddSlot(GridColumns_ExpectedValue, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				CreateGridSlotHeaderWidget(LOCTEXT("ExpectedValueColumn", "Expected"), DefaultMargin)
			];

			Panel->AddSlot(GridColumns_Failures, Row)
			.ColumnSpan(2)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				CreateGridSlotHeaderWidget(LOCTEXT("FailedValueColumn", "Failures"), DefaultMargin)
			];

			Panel->AddSlot(GridColumns_Notify, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				CreateGridSlotHeaderWidget(LOCTEXT("NotifyColumn", "Notify"), DefaultMargin, ETextJustify::Center)
			];
	
			Panel->AddSlot(GridColumns_Fill, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Center)
			[
				CreateGridSlotHeaderWidget(FText(), DefaultMargin, ETextJustify::Left, EVisibility::Hidden)
			];
		}

		Row++;

		int32 CategoryRowIndex = 0;
		for (const FKPIValue& KPIValue : KPIValues)
		{
			const FSlateColor RowBackground = UE::EditorPerformance::Private::GetKPIRowBackgroundColor(CategoryRowIndex++);
			const FKPIValue::EState KPIValueState = KPIValue.GetState();

			const FSlateColor KPIColor = KPIValueState == FKPIValue::Bad ? EStyleColor::Warning : EStyleColor::Foreground;
			const float KPIIconSize = 8.0f;
			const FText& KPIDisplayName = KPIValue.DisplayName;
			const FName& KPIPath = KPIValue.Path;
			const FGuid KPIId = KPIValue.Id;
			const bool bHasHistoryGraph = UE::EditorPerformance::Private::HasKPIHistoryGraph(KPIValue);

			Panel->AddSlot(GridColumns_Name, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				CreateGridSlotWidget(KPIDisplayName, DefaultMargin, ETextJustify::Left, RowBackground)
			];

			Panel->AddSlot(GridColumns_CurrentValue, Row)
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			[
				CreateGridSlotWidget(TAttribute<FText>::CreateLambda([KPIId = KPIValue.Id]()
					{
						FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

						FKPIValue KPIValue;
						if (EditorPerfModule.GetKPIRegistry().GetKPIValue(KPIId, KPIValue))
						{
							if (KPIValue.State == FKPIValue::NotSet)
							{
								return LOCTEXT("PendingValue", "...");
							}
							else
							{
								return FText::FromString(*FKPIValue::GetValueAsString(KPIValue.CurrentValue, KPIValue.DisplayType, KPIValue.CustomDisplayValueGetter));
							}
						}
						else
						{
							return FText();
						}
					}), DefaultMargin, ETextJustify::Left, RowBackground)
			];

			if (KPIValue.ThresholdValue)
			{
				Panel->AddSlot(GridColumns_ExpectedValue, Row)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					CreateGridSlotWidget(TAttribute<FText>::CreateLambda([KPIId = KPIValue.Id]()
						{
							FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

							FKPIValue KPIValue;
							if (EditorPerfModule.GetKPIRegistry().GetKPIValue(KPIId, KPIValue) && KPIValue.ThresholdValue)
							{
								return FText::FromString(*(FKPIValue::GetComparisonAsString(KPIValue.Compare) + FKPIValue::GetValueAsString(KPIValue.ThresholdValue.GetValue(), KPIValue.DisplayType, KPIValue.CustomDisplayValueGetter)));
							}
							else
							{
								return FText();
							}
						}), DefaultMargin, ETextJustify::Left, RowBackground)
				];

				Panel->AddSlot(GridColumns_Failures, Row)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					CreateGridSlotWidget(TAttribute<FText>::CreateLambda([KPIId = KPIValue.Id]()
					{
						FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

						FKPIValue KPIValue;
						if (EditorPerfModule.GetKPIRegistry().GetKPIValue(KPIId, KPIValue))
						{
							return FText::FromString(*FString::Printf(TEXT("%d"), KPIValue.FailureCount));
						}
						else
						{
							return FText();
						}

					}), DefaultMargin, ETextJustify::Left, RowBackground)
				];

				Panel->AddSlot(GridColumns_WarningIcon, Row)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(RowBackground)
					.Padding(DefaultMargin)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image_Lambda([KPIId = KPIValue.Id]()
						{
							FEditorPerformanceModule& EditorPerfModule = FModuleManager::LoadModuleChecked<FEditorPerformanceModule>("EditorPerformance");

							FKPIValue KPIValue;
							if (EditorPerfModule.GetKPIRegistry().GetKPIValue(KPIId, KPIValue))
							{
								if (KPIValue.GetState() == FKPIValue::Bad)
								{
									switch (KPIValue.Severity)
									{
									case FKPIValue::ESeverity::Critical:
										return FAppStyle::Get().GetBrush("EditorPerformance.Report.Critical");
									case FKPIValue::ESeverity::Major:
										return FAppStyle::Get().GetBrush("EditorPerformance.Report.Major");
									case FKPIValue::ESeverity::Minor:
									default:
										return FAppStyle::Get().GetBrush("EditorPerformance.Report.Minor");
									}
								}
								else
								{
									return FAppStyle::GetNoBrush();
								}
							}
							else
							{
								return FAppStyle::GetNoBrush();
							}
						})
					]
				];
			}
			else
			{
				Panel->AddSlot(GridColumns_ExpectedValue, Row)
				.ColumnSpan(3)
				.HAlign(HAlign_Fill)
				.VAlign(VAlign_Fill)
				[
					CreateGridSlotWidget(FText(), DefaultMargin, ETextJustify::Left, RowBackground)
				];
			}

			if (bEnableNotifications && KPIValue.ThresholdValue)
			{
				Panel->AddSlot(GridColumns_Notify, Row)
				.HAlign(HAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(RowBackground)
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::Get().GetBrush("NoBorder"))
						.HAlign(HAlign_Center)
						[
							SNew(SCheckBox)
							.IsChecked_Lambda([KPIPath]() -> ECheckBoxState
								{
									UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();
									if (EditorPerformanceSettings)
									{
										return EditorPerformanceSettings->NotifyList.Find(KPIPath) != INDEX_NONE ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
									}
									else
									{
										return ECheckBoxState::Unchecked;
									}
								})
							.OnCheckStateChanged_Lambda([this, KPIPath](ECheckBoxState NewState)
							{
								UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

								if (EditorPerformanceSettings)
								{
									if (NewState == ECheckBoxState::Checked)
									{
										if (EditorPerformanceSettings->NotifyList.Find(KPIPath) == INDEX_NONE)
										{
											// Add this KPI to the notification list
											EditorPerformanceSettings->NotifyList.Emplace(KPIPath);
										}
									}
									else
									{
										// Remove this KPI to the notification ignore list
										EditorPerformanceSettings->NotifyList.Remove(KPIPath);
									}

									EditorPerformanceSettings->PostEditChange();
									EditorPerformanceSettings->SaveConfig();
								}
							})
						]
					]
				];
			}
			else
			{
				Panel->AddSlot(GridColumns_Notify, Row)
				.HAlign(HAlign_Fill)
				[
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(RowBackground)
				];
			}

			Panel->AddSlot(GridColumns_Fill, Row)
			.HAlign(HAlign_Fill)
			[
				CreateGridSlotWidget(FText(), DefaultMargin, ETextJustify::Left, RowBackground)
			];

			Row++;

			if (bHasHistoryGraph)
			{
				// Asks for no width, as the grid spreads the width of a spanning slot over its columns
				Panel->AddSlot(GridColumns_Name, Row)
				.ColumnSpan(GridColumns_Count)
				.HAlign(HAlign_Fill)
				[
					SNew(SBox)
					.WidthOverride(0.f)
					.Visibility_Lambda([History = KPIValue.GetHistory()]()
					{
						return History.IsValid() && History->GetNumRecorded() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
						.BorderBackgroundColor(RowBackground)
						.Padding(FMargin(ColumnMargin, 4.f))
						[
							UE::EditorPerformance::Private::CreateKPIHistoryGraph(EditorPerfModule.GetKPIRegistry(), KPIValue)
						]
					]
				];

				Row++;
			}
		}
	}

	return Panel;
}

UToolMenu* SEditorPerformanceReportDialog::RegisterSettingsMenu()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return nullptr;
	}

	UToolMenu* SettingsMenu = ToolMenus->RegisterMenu(SettingsMenuName);

	FToolMenuSection& SettingsMenuSection = SettingsMenu->AddSection("Settings", LOCTEXT("Settings", "Settings"));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("Notifications",
			LOCTEXT("EnableNotificationsText", "Notifications"),
			LOCTEXT("EnableNotificationsToolTip", "Enable All Notifications"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){
					UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

					if (EditorPerformanceSettings)
					{
						EditorPerformanceSettings->bEnableNotifications = !EditorPerformanceSettings->bEnableNotifications;
						EditorPerformanceSettings->PostEditChange();
						EditorPerformanceSettings->SaveConfig();

						UpdateGridPanels(0.0f, 0.0f);
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
				{
					const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
					return EditorPerformanceSettings && EditorPerformanceSettings->bEnableNotifications;
				})
			),
			EUserInterfaceActionType::Check));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("Snapshots",
			LOCTEXT("EnableSnapshotsText", "Snapshots"),
			LOCTEXT("EnableSnapshotsToolTip", "Enable Automatic Capture of Unreal Insights Snapshots"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){
					UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

					if (EditorPerformanceSettings)
					{
						EditorPerformanceSettings->bEnableSnapshots = !EditorPerformanceSettings->bEnableSnapshots;
						EditorPerformanceSettings->PostEditChange();
						EditorPerformanceSettings->SaveConfig();
					}

				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
				{
					const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
					return EditorPerformanceSettings && EditorPerformanceSettings->bEnableSnapshots;
				})
			),
			EUserInterfaceActionType::Check));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("Telemetry",
			LOCTEXT("EnableTelemetryText", "Telemetry"),
			LOCTEXT("EnableTelemetryToolTip", "Record Warning Telemetry Events To Analytics System"),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){
					UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

					if (EditorPerformanceSettings)
					{
						EditorPerformanceSettings->bEnableTelemetry = !EditorPerformanceSettings->bEnableTelemetry;
						EditorPerformanceSettings->PostEditChange();
						EditorPerformanceSettings->SaveConfig();
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
				{
					const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
					return EditorPerformanceSettings && EditorPerformanceSettings->bEnableTelemetry;
				})
			),
			EUserInterfaceActionType::Check));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("Throttling",
			LOCTEXT("EnableBackgroundThrottlingText", "Throttling"),
			LOCTEXT("EnableBackgroundThrottlingToolTip", "Enable CPU throttling when the Editor is in the background."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){
					UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

					if (EditorPerformanceSettings)
					{
						EditorPerformanceSettings->bThrottleCPUWhenNotForeground = !EditorPerformanceSettings->bThrottleCPUWhenNotForeground;
						EditorPerformanceSettings->PostEditChange();
						EditorPerformanceSettings->SaveConfig();
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
				{
					const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
					return EditorPerformanceSettings && EditorPerformanceSettings->bThrottleCPUWhenNotForeground;
				})
			),
			EUserInterfaceActionType::Check));

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("Diagnostics",
			LOCTEXT("EnableShowFrameRateAndMemoryText", "Diagnostics"),
			LOCTEXT("EnableShowFrameRateAndMemoryToolTip", "Show the Frame Rate, Memory and Stalls."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([this](){
					UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();

					if (EditorPerformanceSettings)
					{
						EditorPerformanceSettings->bShowFrameRateAndMemory = !EditorPerformanceSettings->bShowFrameRateAndMemory;
						EditorPerformanceSettings->PostEditChange();
						EditorPerformanceSettings->SaveConfig();
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this]()
				{
					const UEditorPerformanceSettings* EditorPerformanceSettings = GetDefault<UEditorPerformanceSettings>();
					return EditorPerformanceSettings && EditorPerformanceSettings->bShowFrameRateAndMemory;
				})
			),
			EUserInterfaceActionType::Check));

	SettingsMenuSection.AddSeparator(NAME_None);

	SettingsMenuSection.AddEntry(
		FToolMenuEntry::InitMenuEntry("AllSettings",
			LOCTEXT("OpenSettingsText", "More Editor Performance Settings..."),
			LOCTEXT("OpenSettingsToolTip", "Open the Editor Performance Settings Tab."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateLambda([]()
				{
					FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer("Editor", "General", "EditorPerformanceSettings");
				}),
				FCanExecuteAction()
			)));

	return SettingsMenu;
}

TSharedRef<SWidget> SEditorPerformanceReportDialog::CreateSettingsMenuWidget()
{
	UToolMenus* ToolMenus = UToolMenus::Get();
	if (!ToolMenus)
	{
		return SNullWidget::NullWidget;
	}

	UToolMenu* SettingsMenu = ToolMenus->FindMenu(SettingsMenuName);

	if (!SettingsMenu)
	{
		SettingsMenu = RegisterSettingsMenu();
	}

	if (SettingsMenu)
	{
		return ToolMenus->GenerateWidget(SettingsMenu);
	}
	else
	{
		return SNullWidget::NullWidget;
	}
}

#undef LOCTEXT_NAMESPACE
