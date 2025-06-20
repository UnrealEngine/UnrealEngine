// Copyright Epic Games, Inc. All Rights Reserved.
#include "Views/SoundPlotsWidgetView.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsStyle.h"
#include "Features/IModularFeatures.h"
#include "Widgets/Input/SComboBox.h"

#if WITH_EDITOR
#include "Editor.h"
#else
#include "AudioInsightsComponent.h"
#include "AudioInsightsTimingViewExtender.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	FSoundPlotsWidgetView::FSoundPlotsWidgetView(TMap<FName, FSoundPlotsWidgetView::FPlotColumnInfo>&& InColumnInfo, const TFunctionRef<bool(const IDashboardDataTreeViewEntry& InEntry)> InIsPlotEnabledForEntryFunc)
		: ColumnInfo(InColumnInfo)
		, IsPlotEnabledForEntryFunc(InIsPlotEnabledForEntryFunc)
	{
		FTraceModule& AudioInsightsTraceModule = static_cast<FTraceModule&>(FAudioInsightsModule::GetChecked().GetTraceModule());
		AudioInsightsTraceModule.OnAnalysisStarting.AddRaw(this, &FSoundPlotsWidgetView::OnAnalysisStarting);
	}

	FSoundPlotsWidgetView::~FSoundPlotsWidgetView()
	{
		if (FModuleManager::Get().IsModuleLoaded("AudioInsights") && IModularFeatures::Get().IsModularFeatureAvailable(TraceServices::ModuleFeatureName))
		{
			FTraceModule& TraceModule = static_cast<FTraceModule&>(FAudioInsightsModule::GetChecked().GetTraceModule());
			TraceModule.OnAnalysisStarting.RemoveAll(this);
		}
	}

	TSharedRef<SWidget> FSoundPlotsWidgetView::MakeWidget()
	{
#if WITH_EDITOR
		FEditorDelegates::PostPIEStarted.AddSP(this, &FSoundPlotsWidgetView::OnPIEStarted);
		FEditorDelegates::EndPIE.AddSP(this, &FSoundPlotsWidgetView::OnPIEStopped);
		FEditorDelegates::PausePIE.AddSP(this, &FSoundPlotsWidgetView::OnPIEPaused);
		FEditorDelegates::ResumePIE.AddSP(this, &FSoundPlotsWidgetView::OnPIEResumed);

		FTraceAuxiliary::OnTraceStopped.AddSP(this, &FSoundPlotsWidgetView::OnTraceStopped);
#else
		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();

		AudioInsightsModule.GetTimingViewExtender().OnTimingViewTimeMarkerChanged.AddSP(this, &FSoundPlotsWidgetView::OnTimingViewTimeMarkerChanged);

		const TSharedPtr<FAudioInsightsComponent> AudioInsightsComponent = AudioInsightsModule.GetAudioInsightsComponent();
		if (AudioInsightsComponent.IsValid())
		{
			AudioInsightsComponent->OnTabSpawn.AddSP(this, &FSoundPlotsWidgetView::OnAudioInsightsComponentTabSpawn);
			AudioInsightsComponent->OnSessionAnalysisCompleted.AddSP(this, &FSoundPlotsWidgetView::OnSessionAnalysisCompleted);
		}
#endif // WITH_EDITOR

		return MakePlotsWidget();
	}

	void FSoundPlotsWidgetView::ProcessPlotData(const TArray<TSharedPtr<IDashboardDataTreeViewEntry>>& DataViewEntries)
	{
		if (!PlotWidgetMetadataPerCurve.IsValid() || DataViewEntries.IsEmpty() || GameState == EGameState::Paused)
		{
			return;
		}

		// Process new data
		bool bHasNewMetadata = false;
		for (const TSharedPtr<IDashboardDataTreeViewEntry>& DataEntry : DataViewEntries)
		{
			CollectDataRecursive(DataEntry, bHasNewMetadata);
		}

		// Set metadata for each widget if updated
		if (bHasNewMetadata)
		{
			PlotWidget->SetCurvesMetadata(PlotWidgetMetadataPerCurve);
		}

		// Remove old points and set curve data for each widget
#if WITH_EDITOR
		const double PlotDrawLimitTimestamp = CurrentTimestamp - BeginTimestamp - (MaxPlotHistorySeconds + 0.2 /* extra grace time to avoid curve cuts being displayed */);
#endif // WITH_EDITOR

		const TSharedPtr<FPointDataPerCurveMap> CurveDataMapPtr = *PlotWidgetCurveIdToPointDataMapPerColumn.Find(SelectedPlotColumnName);
		if (CurveDataMapPtr.IsValid())
		{
#if WITH_EDITOR
			// Remove points that are older than max history limit from the most recent timestamp
			for (auto& [CurveId, CurvePoints] : *CurveDataMapPtr)
			{
				const int32 FoundIndex = CurvePoints.IndexOfByPredicate([&PlotDrawLimitTimestamp](const FDataPoint& InDataPoint)
				{
					return InDataPoint.Key >= PlotDrawLimitTimestamp;
				});

				if (FoundIndex > 0)
				{
					CurvePoints.RemoveAt(0, FoundIndex, EAllowShrinking::No);
				}
			}
#endif // WITH_EDITOR

			if (!CurveDataMapPtr->IsEmpty())
			{
				PlotWidget->SetCurvesPointData(CurveDataMapPtr);
				PlotWidget->SetYValueFormattingOptions(*GetPlotColumnNumberFormat(SelectedPlotColumnName));
			}
		}
	}

	void FSoundPlotsWidgetView::OnAnalysisStarting(const double Timestamp)
	{
#if WITH_EDITOR
		BeginTimestamp = Timestamp - GStartTime;
#else
		BeginTimestamp = 0.0;
#endif // WITH_EDITOR
	}

#if WITH_EDITOR
	void FSoundPlotsWidgetView::OnPIEStarted(bool bSimulating)
	{
		GameState = EGameState::Running;
	}

	void FSoundPlotsWidgetView::OnPIEStopped(bool bSimulating)
	{
		GameState = EGameState::Stopped;
	}

	void FSoundPlotsWidgetView::OnPIEPaused(bool bSimulating)
	{
		GameState = EGameState::Paused;
	}

	void FSoundPlotsWidgetView::OnPIEResumed(bool bSimulating)
	{
		GameState = EGameState::Running;
	}

	void FSoundPlotsWidgetView::OnTraceStopped(FTraceAuxiliary::EConnectionType InTraceType, const FString& InTraceDestination)
	{
		ResetPlots();
	}
#else
	void FSoundPlotsWidgetView::OnAudioInsightsComponentTabSpawn()
	{
		const TSharedPtr<const FAudioInsightsComponent> AudioInsightsComponent = FAudioInsightsModule::GetChecked().GetAudioInsightsComponent();
		if (AudioInsightsComponent.IsValid())
		{
			GameState = AudioInsightsComponent->GetIsLiveSession() ? EGameState::Running : EGameState::Stopped;
		}
	}

	void FSoundPlotsWidgetView::OnSessionAnalysisCompleted()
	{
		GameState = EGameState::Stopped;
	}

	void FSoundPlotsWidgetView::OnTimingViewTimeMarkerChanged(double InTimeMarker)
	{
		CurrentTimestamp = InTimeMarker;
	}
#endif // WITH_EDITOR

	TSharedRef<SWidget> FSoundPlotsWidgetView::MakePlotsWidget()
	{
		// Initialize column options and initially selected column
		ColumnInfo.GenerateKeyArray(ColumnNames);

		if (ColumnNames.IsEmpty())
		{
			return SNullWidget::NullWidget;
		}

		SelectedPlotColumnName = ColumnNames[0];

		// Initialize curve data and metadata
		if (!PlotWidgetMetadataPerCurve.IsValid())
		{
			PlotWidgetMetadataPerCurve = MakeShared<TMap<int32, SAudioCurveView::FCurveMetadata>>();
			for (const FName& ColumnName : ColumnNames)
			{
				TSharedPtr<FPointDataPerCurveMap> PointDataPerCurveMap = MakeShared<FPointDataPerCurveMap>();
				PlotWidgetCurveIdToPointDataMapPerColumn.Emplace(ColumnName, MoveTemp(PointDataPerCurveMap));
				ColumnNameToLatestTimestamp.Emplace(ColumnName, MakeShared<FLatestTimestampPerCurveMap>());
			}
		}

		SAssignNew(PlotWidget, SAudioCurveView)
			.ViewRange_Lambda([this]() { return GetViewRange(); })
			.PixelSnappingMethod(EWidgetPixelSnapping::Disabled);

		PlotWidget->SetYValueFormattingOptions(*GetPlotColumnNumberFormat(SelectedPlotColumnName));
		PlotWidget->SetInitYAxisRange(GetPlotColumnDefaultYRange(SelectedPlotColumnName));

		// Create plot column combo box widgets  
		auto CreatePlotColumnComboBoxWidget = [this]()
		{
			return SNew(SComboBox<FName>)
				.ToolTipText(LOCTEXT("SoundPlotsWidgetView_SelectPlotColumnDescription", "Select a column from the table to plot."))
				.OptionsSource(&ColumnNames)
				.OnGenerateWidget_Lambda([this](const FName& ColumnName)
				{
					return SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text(GetPlotColumnDisplayName(ColumnName));
				})
				.OnSelectionChanged_Lambda([this](FName NewColumnName, ESelectInfo::Type)
				{
					SelectedPlotColumnName = NewColumnName;
					if (TSharedPtr<FPointDataPerCurveMap>* DataMap = PlotWidgetCurveIdToPointDataMapPerColumn.Find(NewColumnName))
					{
						PlotWidget->SetCurvesPointData(*DataMap);
						PlotWidget->SetYValueFormattingOptions(*GetPlotColumnNumberFormat(NewColumnName));
						PlotWidget->SetInitYAxisRange(GetPlotColumnDefaultYRange(NewColumnName));
					}
				})
				[
					SNew(STextBlock)
					.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					.Text_Lambda([this]()
					{
						return GetPlotColumnDisplayName(SelectedPlotColumnName);
					})
				];
		};

		return SNew(SVerticalBox)
			.Clipping(EWidgetClipping::ClipToBounds)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			[
				SNew(SSimpleTimeSlider)
				.ViewRange_Lambda([this]() { return GetViewRange(); })
				.ClampRangeHighlightSize(0.0f) // Hide clamp range
				.ScrubPosition_Lambda([]() { return TNumericLimits<double>::Lowest(); }) // Hide scrub
				.PixelSnappingMethod(EWidgetPixelSnapping::Disabled)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Fill)
			[
				CreatePlotColumnComboBoxWidget()
			]
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			[
				PlotWidget.ToSharedRef()
			];
	}

	void FSoundPlotsWidgetView::CollectDataRecursive(const TSharedPtr<IDashboardDataTreeViewEntry>& Entry, bool& bOutHasNewMetadata)
	{
		if (!Entry.IsValid())
		{
			return;
		}

		const uint32 SourceId = Entry->GetEntryID();
		const bool bPlotIsEnabled = IsPlotEnabledForEntryFunc(*Entry);

		if (SourceId == INDEX_NONE || !bPlotIsEnabled)
		{
			for (const TSharedPtr<IDashboardDataTreeViewEntry>& ChildEntry : Entry->Children)
			{
				CollectDataRecursive(ChildEntry, bOutHasNewMetadata);
			}

			return;
		}

		// For each column, get the array for this data point's source id and add the value to that data array
		for (const auto& [ColumnName, DataMap] : PlotWidgetCurveIdToPointDataMapPerColumn)
		{
			// Get the data point array for this source id, or add new point
			TArray<FPlotCurvePoint>* DataPoints = DataMap->Find(SourceId);

			if (DataPoints == nullptr)
			{
				DataPoints = &DataMap->Add(SourceId);

				TSharedPtr<FLatestTimestampPerCurveMap>* LatestTimestamp = ColumnNameToLatestTimestamp.Find(ColumnName);
				if (LatestTimestamp && LatestTimestamp->IsValid() && !(*LatestTimestamp)->Contains(SourceId))
				{
					(*LatestTimestamp)->Add(SourceId);
				}
			}

			auto DataFunc = GetPlotColumnDataFunc(ColumnName);
			if (!DataFunc.IsSet())
			{
				continue;
			}

			const ::Audio::TCircularAudioBuffer<FDataPoint>& TimeStampedValues = (DataFunc)(*Entry);

			const ::Audio::DisjointedArrayView<const FDataPoint> TimeStampedValuesDisjointedArrayView = TimeStampedValues.PeekInPlace(TimeStampedValues.Num());

			const TFunction<float(const float)> UnitConversionFunc = GetPlotColumnUnitConversionFunc(ColumnName);

			for (const auto& [Timestamp, Value] : TimeStampedValuesDisjointedArrayView.FirstBuffer)
			{
				TSharedPtr<FLatestTimestampPerCurveMap>* LatestTimestampMap = ColumnNameToLatestTimestamp.Find(ColumnName);
				if (LatestTimestampMap && LatestTimestampMap->IsValid())
				{
					double* LatestColumnTimestep = (*LatestTimestampMap)->Find(SourceId);
					if (LatestColumnTimestep)
					{
						if (Timestamp < *LatestColumnTimestep)
						{
							continue;
						}
						else
						{
							*LatestColumnTimestep = Timestamp;
						}
					}
				}

				CurrentTimestamp = FMath::Max(CurrentTimestamp, Timestamp);

#if WITH_EDITOR
				const double DataPointTime = Timestamp - BeginTimestamp;
#else
				const double DataPointTime = Timestamp;
#endif // WITH_EDITOR
				DataPoints->Emplace(DataPointTime, UnitConversionFunc.IsSet() ? UnitConversionFunc(Value) : Value);
			}
		}

		// Create metadata for this curve if necessary
		if (!PlotWidgetMetadataPerCurve->Contains(SourceId))
		{
			FPlotCurveMetadata& NewMetadata = PlotWidgetMetadataPerCurve->Add(SourceId);
			NewMetadata.CurveColor = FLinearColor(FColor::MakeRandomColor());
			NewMetadata.DisplayName = Entry->GetDisplayName();
			bOutHasNewMetadata = true;
		}

		for (const TSharedPtr<IDashboardDataTreeViewEntry>& ChildEntry : Entry->Children)
		{
			CollectDataRecursive(ChildEntry, bOutHasNewMetadata);
		}
	}

	void FSoundPlotsWidgetView::ResetPlots()
	{
		for (const auto& [ColumnName, PointDataPerCurveMap] : PlotWidgetCurveIdToPointDataMapPerColumn)
		{
			PointDataPerCurveMap->Empty();
		}

		for (auto& [ColumnName, LatestTimestampsPerPlot] : ColumnNameToLatestTimestamp)
		{
			LatestTimestampsPerPlot->Empty();
		}

		if (PlotWidgetMetadataPerCurve.IsValid())
		{
			PlotWidgetMetadataPerCurve->Empty();
		}

		BeginTimestamp = TNumericLimits<double>::Max();
		CurrentTimestamp = TNumericLimits<double>::Lowest();
	}

	const TFunction<const::Audio::TCircularAudioBuffer<FDataPoint>& (const IDashboardDataTreeViewEntry& InData)> FSoundPlotsWidgetView::GetPlotColumnDataFunc(const FName& ColumnName)
	{
		return ColumnInfo.Find(ColumnName)->DataFunc;
	}

	const TFunction<float(const float)> FSoundPlotsWidgetView::GetPlotColumnUnitConversionFunc(const FName& ColumnName)
	{
		return ColumnInfo.Find(ColumnName)->UnitConversionFunc;
	}

	const FNumberFormattingOptions* FSoundPlotsWidgetView::GetPlotColumnNumberFormat(const FName& ColumnName)
	{
		if (const FSoundPlotsWidgetView::FPlotColumnInfo* PlotColumnInfo = ColumnInfo.Find(ColumnName))
		{
			if (PlotColumnInfo->GetFormatOptionsFunc.IsSet())
			{
				return PlotColumnInfo->GetFormatOptionsFunc();
			}
		}
		return nullptr;
	}

	const FVector2f FSoundPlotsWidgetView::GetPlotColumnDefaultYRange(const FName& ColumnName)
	{
		if (const FSoundPlotsWidgetView::FPlotColumnInfo* PlotColumnInfo = ColumnInfo.Find(ColumnName))
		{
			if (PlotColumnInfo->GetDefaultYDataRangeFunc.IsSet())
			{
				return PlotColumnInfo->GetDefaultYDataRangeFunc();
			}
		}
		return FVector2f(0.0f, 1.0f);
	}

	const FText FSoundPlotsWidgetView::GetPlotColumnDisplayName(const FName& ColumnName)
	{
		if (const FSoundPlotsWidgetView::FPlotColumnInfo* PlotColumnInfo = ColumnInfo.Find(ColumnName))
		{
			return PlotColumnInfo->ColumnDisplayName;
		}
		return FText::GetEmpty();
	}

	TRange<double> FSoundPlotsWidgetView::GetViewRange()
	{
		if (BeginTimestamp == TNumericLimits<double>::Max())
		{
			return TRange<double>(0, MaxPlotHistorySeconds);
		}

		double RangeUpperBound = 0.0;

#if WITH_EDITOR
		const double CurrentTime = FPlatformTime::Seconds() - GStartTime;

		double TimestampsDiff = 0.0;

		const bool bAnyMessageReceived = CurrentTimestamp != TNumericLimits<double>::Lowest();

		if (GameState != EGameState::Paused && bAnyMessageReceived)
		{
			const double RelativeCurrentTime = CurrentTime - BeginTimestamp;
			TimestampsDiff = RelativeCurrentTime - (CurrentTimestamp - BeginTimestamp);
		}

		const double FinalCurrentTime = bAnyMessageReceived ? CurrentTimestamp : CurrentTime;

		constexpr double RangeAlignmentOffset = 0.2;
		RangeUpperBound = FinalCurrentTime - BeginTimestamp + TimestampsDiff - RangeAlignmentOffset;
#else
		const TSharedPtr<const FAudioInsightsComponent> AudioInsightsComponent = FAudioInsightsModule::GetChecked().GetAudioInsightsComponent();
		if (AudioInsightsComponent.IsValid() && !AudioInsightsComponent->GetIsLiveSession())
		{
			return TRange<double>(CurrentTimestamp - MaxPlotHistorySeconds, CurrentTimestamp);
		}
		else
		{
			const double CurrentTime = FPlatformTime::Seconds();
			const double DeltaTime = CurrentTime - PreviousTime;

			PreviousTime = CurrentTime;

			const double TraceCurrentDurationSeconds = FAudioInsightsModule::GetChecked().GetTimingViewExtender().GetCurrentDurationSeconds();

			CurrentRangeUpperBound = FMath::FInterpTo(CurrentRangeUpperBound, TraceCurrentDurationSeconds, DeltaTime, 1.0);

			constexpr double RangeAlignmentOffset = 0.9;
			RangeUpperBound = CurrentRangeUpperBound + RangeAlignmentOffset;
		}
#endif // WITH_EDITOR

		return TRange<double>(RangeUpperBound - MaxPlotHistorySeconds, RangeUpperBound);
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE
