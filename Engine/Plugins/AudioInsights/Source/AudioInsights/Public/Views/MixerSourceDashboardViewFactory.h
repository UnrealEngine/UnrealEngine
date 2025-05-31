// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Framework/Docking/TabManager.h"
#include "Messages/MixerSourceTraceMessages.h"
#include "Views/SAudioCurveView.h"
#include "Views/TableDashboardViewFactory.h"
#include "Widgets/Input/SCheckBox.h"

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	class FMixerSourceDashboardViewFactory : public FTraceObjectTableDashboardViewFactory
	{
	public:
		UE_API FMixerSourceDashboardViewFactory();
		struct FPlotColumnInfo
		{
			const TFunctionRef<const ::Audio::TCircularAudioBuffer<FDataPoint>&(const IDashboardDataViewEntry& InData)> DataFunc;
			const FNumberFormattingOptions* FormatOptions;
		};

		UE_API virtual ~FMixerSourceDashboardViewFactory();

		UE_API virtual FName GetName() const override;
		UE_API virtual FText GetDisplayName() const override;
		UE_API virtual FSlateIcon GetIcon() const override;
		UE_API virtual EDefaultDashboardTabStack GetDefaultTabStack() const override;
		UE_API virtual void ProcessEntries(FTraceTableDashboardViewFactory::EProcessReason Reason) override;
		UE_API virtual TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> OwnerTab, const FSpawnTabArgs& SpawnTabArgs) override;

		// Maximum amount of data history kept for plots (in seconds)
		static UE_API const double MaxPlotHistorySeconds;
		// Maximum number of sources to plot at once 
		static UE_API const int32 MaxPlotSources; 

#if WITH_EDITOR
		DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnUpdateMuteSoloState, ECheckBoxState /*MuteState*/, ECheckBoxState /*SoloState*/, const FString& /*CurrentFilterString*/);
		UE_API inline static FOnUpdateMuteSoloState OnUpdateMuteSoloState;
#endif // WITH_EDITOR

	protected:
		UE_API virtual const TMap<FName, FTraceTableDashboardViewFactory::FColumnData>& GetColumns() const override;
		UE_API virtual void SortTable() override;

		UE_API TSharedRef<SWidget> MakePlotsWidget();

	private:
		using FPlotCurvePoint = SAudioCurveView::FCurvePoint;
		using FPointDataPerCurveMap = TMap<int32, TArray<FPlotCurvePoint>>; // Map of source id to data point array 
		using FPlotCurveMetadata = SAudioCurveView::FCurveMetadata;

		UE_API void OnAnalysisStarting(const double Timestamp);

#if WITH_EDITOR
		UE_API void OnPIEStarted(bool bSimulating);
		UE_API void OnPIEStopped(bool bSimulating);
		UE_API void OnPIEPaused(bool bSimulating);
		UE_API void OnPIEResumed(bool bSimulating);
#else
		UE_API void OnAudioInsightsComponentTabSpawn();
		UE_API void OnSessionAnalysisCompleted();
		UE_API void OnTimingViewTimeMarkerChanged(double InTimeMarker);
#endif // WITH_EDITOR

		UE_API void ResetPlots();
		UE_API void UpdatePlotsWidgetsData();

#if !WITH_EDITOR
		UE_API void FilterOfflinePlots(const FString& InFilterString, TMap<int32, FPlotCurveMetadata>& InPlotWidgetMetadataPerCurve);
#endif // !WITH_EDITOR

#if WITH_EDITOR
		UE_API void UpdateMuteSoloState();
#endif // WITH_EDITOR

		// Column information used by plot widgets, keyed by column name. These keys should be a subset of the keys in GetColumns(). 
		UE_API const TMap<FName, FPlotColumnInfo>& GetPlotColumnInfo();
		UE_API const TFunctionRef<const ::Audio::TCircularAudioBuffer<FDataPoint>&(const IDashboardDataViewEntry& InData)> GetPlotColumnDataFunc(const FName& ColumnName);
		UE_API const FNumberFormattingOptions* GetPlotColumnNumberFormat(const FName& ColumnName);
		UE_API const FText GetPlotColumnDisplayName(const FName& ColumnName);

#if WITH_EDITOR
		UE_API TSharedRef<SWidget> MakeMuteSoloWidget();

		UE_API void ToggleMuteForAllItems(ECheckBoxState NewState);
		UE_API void ToggleSoloForAllItems(ECheckBoxState NewState);

		UE_API TSharedRef<FTabManager::FLayout> LoadLayoutFromConfig();
		UE_API void SaveLayoutToConfig();
#endif // WITH EDITOR

		UE_API TSharedRef<SWidget> MakeAmpDisplayModeWidget();
		UE_API TSharedRef<SWidget> MakePlotsButtonWidget();
		UE_API void TogglePlotsTabVisibility(ECheckBoxState InCheckboxState);

		UE_API TSharedRef<SDockTab> CreateMixerSourcesTab(const FSpawnTabArgs& Args);
		UE_API TSharedRef<SDockTab> CreatePlotsTab(const FSpawnTabArgs& Args);

		UE_API void RegisterTabSpawners();
		UE_API void UnregisterTabSpawners();

		UE_API TSharedRef<FTabManager::FLayout> GetDefaultTabLayout();

		FCheckBoxStyle MuteToggleButtonStyle;
		FCheckBoxStyle SoloToggleButtonStyle;

		TSharedPtr<SCheckBox> MuteToggleButton;
		TSharedPtr<SCheckBox> SoloToggleButton;

		TSharedPtr<SCheckBox> PlotsButton;

		// Curve points per timestamp per source id per column name 
		TMap<FName, TSharedPtr<FPointDataPerCurveMap>> PlotWidgetCurveIdToPointDataMapPerColumn;
		// SourceId to metadata for the corresponding curve
		TSharedPtr<TMap<int32, FPlotCurveMetadata>> PlotWidgetMetadataPerCurve;
		
		// Column names for plot selector widget 
		TArray<FName> ColumnNames;
		
		enum class EGameState : uint8
		{
			Running,
			Stopped,
			Paused
		};

		EGameState GameState = EGameState::Stopped;

		double BeginTimestamp = TNumericLimits<double>::Max();
		double CurrentTimestamp = TNumericLimits<double>::Lowest();

		const static int32 NumPlotWidgets = 1;
		TArray<FName> SelectedPlotColumnNames;
		TArray<TSharedPtr<SAudioCurveView>> PlotWidgets;

		TSharedPtr<SWidget> PlotsWidget;

		TSharedPtr<FTabManager> MixerSourcesTabManager;
		TSharedPtr<FWorkspaceItem> MixerSourcesWorkspace;

		bool bDisplayAmpPeakInDb = true;

#if WITH_EDITOR
		// State of the mute and solo buttons
		ECheckBoxState MuteState = ECheckBoxState::Unchecked;
		ECheckBoxState SoloState = ECheckBoxState::Unchecked;
		FString CurrentFilterString;
#else
		double PreviousTime = 0.0;
		double CurrentRangeUpperBound = 0.0;
#endif // WITH_EDITOR
	};
} // namespace UE::Audio::Insights

#undef UE_API
