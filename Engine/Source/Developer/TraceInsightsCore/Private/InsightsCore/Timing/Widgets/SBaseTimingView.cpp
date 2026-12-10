// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InsightsCore/Timing/Widgets/SBaseTimingView.h"

#include "Features/IModularFeatures.h"
#include "Fonts/FontMeasure.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "Layout/WidgetPath.h"
#include "Logging/MessageLog.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

// TraceServices
#include "TraceServices/Model/AnalysisSession.h"

// TraceInsightsCore
#include "InsightsCore/Common/InsightsCoreStyle.h"
#include "InsightsCore/Common/Log.h"
#include "InsightsCore/Common/PaintUtils.h"
#include "InsightsCore/Common/Stopwatch.h"
#include "InsightsCore/Common/TimeUtils.h"
#include "InsightsCore/Filter/ViewModels/FilterConfigurator.h"
#include "InsightsCore/Filter/ViewModels/TimeFilterValueConverter.h"
#include "InsightsCore/Timing/ViewModels/BaseTimingTrack.h"
#include "InsightsCore/Timing/ViewModels/DrawHelpers.h"
#include "InsightsCore/Timing/ViewModels/GraphSeries.h"
#include "InsightsCore/Timing/ViewModels/GraphTrack.h"
#include "InsightsCore/Timing/ViewModels/ITimingViewExtender.h"
#include "InsightsCore/Timing/ViewModels/QuickFind.h"
#include "InsightsCore/Timing/ViewModels/TimeMarker.h"
#include "InsightsCore/Timing/ViewModels/TimeRulerTrack.h"
#include "InsightsCore/Timing/ViewModels/TimingEvent.h"
#include "InsightsCore/Timing/ViewModels/TimingEventSearch.h"
#include "InsightsCore/Timing/ViewModels/TimingEventsTrack.h"
#include "InsightsCore/Timing/ViewModels/TimingViewDrawHelper.h"
#include "InsightsCore/Timing/Widgets/BaseTimingViewCommands.h"
#include "InsightsCore/Timing/Widgets/GoToTimeTimingViewFeature.h"
#include "InsightsCore/Timing/Widgets/ITimingViewFeature.h"
#include "InsightsCore/Timing/Widgets/SQuickFind.h"
#include "InsightsCore/Timing/Widgets/STimingViewTrackList.h"

#include <limits>

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::STimingView"

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

class FScopedLog
{
public:
	FScopedLog(const TCHAR* InName, double InMinDuration = 0.001)
		: Name(InName), MinDuration(InMinDuration)
	{
		Stopwatch.Start();
	}

	~FScopedLog()
	{
		Stopwatch.Stop();
		const double Duration = Stopwatch.GetAccumulatedTime();
		if (Duration > MinDuration)
		{
			UE_LOGF(LogInsights, Log, "%ls took %.3f seconds.", Name, Duration);
		}
	}

private:
	UE::Insights::FStopwatch Stopwatch;
	const TCHAR* Name;
	double MinDuration = 0.0;
};

#define INSIGHTS_SCOPED_LOG(Name) \
	FScopedLog ScopedLog(TEXT(#Name));

////////////////////////////////////////////////////////////////////////////////////////////////////

SBaseTimingView::SBaseTimingView()
	: TimeRulerTrack(MakeShared<FTimeRulerTrack>())
	, DefaultTimeMarker(MakeShared<FTimeMarker>())
	, WhiteBrush(FAppStyle::Get().GetBrush("WhiteBrush"))
	, MainFont(FAppStyle::Get().GetFontStyle("SmallFont"))
{
	DefaultTimeMarker->SetName(TEXT(""));
	DefaultTimeMarker->SetColor(FLinearColor(0.85f, 0.5f, 0.03f, 0.5f));

	ExtensionOverlay = SNew(SOverlay).Visibility(EVisibility::SelfHitTestInvisible);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SBaseTimingView::~SBaseTimingView()
{
	ShutdownSession();

	CloseQuickFindTab();
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(QuickFindTabId);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ShutdownSession()
{
	if (bIsSessionShutDown)
	{
		return;
	}
	bIsSessionShutDown = true;

	// The track lists are cleared before OnEndSession, so an extender that removes its tracks there
	// (RemoveTrack) finds nothing to remove and no OnTrackRemoved is broadcast during destruction.
	AllTracks.Reset();
	TopDockedTracks.Reset();
	BottomDockedTracks.Reset();
	ScrollableTracks.Reset();
	ForegroundTracks.Reset();

	SelectedEvent.Reset();
	CustomFilterConfigurator.Reset();

	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->OnEndSession(*this);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::Construct(const FArguments& InArgs, FName InViewName)
{
	ViewName = InViewName;

	bIsSimplifiedMode = InArgs._SimplifiedMode;

	OnGetAnalysisSessionDelegate = InArgs._OnGetAnalysisSession;
	OnIsDebugInfoEnabledDelegate = InArgs._OnIsDebugInfoEnabled;
	OnGetLogListingNameDelegate = InArgs._OnGetLogListingName;
	OnLoadSettingsDelegate = InArgs._OnLoadSettings;
	OnSaveSettingDelegate = InArgs._OnSaveSetting;
	OnAlignAutoScrollStartTimeDelegate = InArgs._OnAlignAutoScrollStartTime;
	OnLoadGoToTimeSettingsDelegate = InArgs._OnLoadGoToTimeSettings;
	OnSaveGoToTimeSettingsDelegate = InArgs._OnSaveGoToTimeSettings;

	GraphTrack = CreateMainGraphTrack();

	AddFeature(MakeShared<FGoToTimeTimingViewFeature>(
		FOnLoadGoToTimeSettings::CreateSP(this, &SBaseTimingView::LoadGoToTimeSettings),
		FOnSaveGoToTimeSettings::CreateSP(this, &SBaseTimingView::SaveGoToTimeSettings)));

	FSlimHorizontalToolBarBuilder LeftToolbar(nullptr, FMultiBoxCustomization::None);
	LeftToolbar.SetStyle(&FInsightsCoreStyle::Get(), "SecondaryToolbar");

	LeftToolbar.BeginSection("Menus");
	LeftToolbar.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SBaseTimingView::MakeAllTracksMenu),
		LOCTEXT("AllTracksMenu", "All Tracks"),
		LOCTEXT("AllTracksMenuToolTip", "The list of all available tracks"),
		FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.AllTracksMenu.ToolBar"));
	LeftToolbar.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SBaseTimingView::MakeCpuGpuTracksFilterMenu),
		LOCTEXT("CpuGpuTracksMenu", "CPU/GPU"),
		LOCTEXT("CpuGpuTracksMenuToolTip", "The CPU/GPU timing tracks"),
		FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.CpuGpuTracksMenu.ToolBar"));

	if (!bIsSimplifiedMode)
	{
		LeftToolbar.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SBaseTimingView::MakeOtherTracksFilterMenu),
			LOCTEXT("OtherTracksMenu", "Other"),
			LOCTEXT("OtherTracksMenuToolTip", "Other type of tracks"),
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.OtherTracksMenu.ToolBar"));
		LeftToolbar.AddComboButton(
			FUIAction(),
			FOnGetContent::CreateSP(this, &SBaseTimingView::MakePluginTracksFilterMenu),
			LOCTEXT("PluginTracksMenu", "Plugins"),
			LOCTEXT("PluginTracksMenuToolTip", "Tracks added by plugins"),
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.PluginTracksMenu.ToolBar"));
	}

	LeftToolbar.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SBaseTimingView::MakeViewModeMenu),
		LOCTEXT("ViewModeMenu", "View Mode"),
		LOCTEXT("ViewModeMenuToolTip", "Various options for the Timing view"),
		FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.ViewModeMenu.ToolBar"));
	LeftToolbar.EndSection();

	//////////////////////////////////////////////////

	FSlimHorizontalToolBarBuilder RightToolbar(nullptr, FMultiBoxCustomization::None);
	RightToolbar.SetStyle(&FInsightsCoreStyle::Get(), "SecondaryToolbar2");

	FUIAction AutoScrollToggleButtonAction;
	AutoScrollToggleButtonAction.GetActionCheckState.BindLambda([this]
	{
		return bAutoScroll ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	});
	AutoScrollToggleButtonAction.ExecuteAction.BindLambda([this]
	{
		SetAutoScroll(!bAutoScroll);
		Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::HInvalidated);
	});

	RightToolbar.BeginSection("Auto-Scroll");
	RightToolbar.AddToolBarButton(
		AutoScrollToggleButtonAction,
		NAME_None,
		TAttribute<FText>(),
		LOCTEXT("AutoScrollToolTip", "Auto-Scroll"),
		FSlateIcon(FInsightsCoreStyle::GetStyleSetName(),"Icons.AutoScroll"),
		EUserInterfaceActionType::ToggleButton);
	RightToolbar.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSP(this, &SBaseTimingView::MakeAutoScrollOptionsMenu),
		TAttribute<FText>(),
		LOCTEXT("AutoScrollOptionsToolTip", "Auto-Scroll Options"),
		TAttribute<FSlateIcon>(),
		true);
	RightToolbar.EndSection();

	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->ExtendMenuToolbars(*this, LeftToolbar, RightToolbar);
		}
	}

	ExtendToolbars(LeftToolbar, RightToolbar);

	//////////////////////////////////////////////////

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)

		+ SOverlay::Slot()
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(0.0f, 0.0f, 10.0f, 0.0f))
		[
			SAssignNew(HorizontalScrollBar, SScrollBar)
			.Orientation(Orient_Horizontal)
			.AlwaysShowScrollbar(false)
			.Visibility(EVisibility::Visible)
			.OnUserScrolled(this, &SBaseTimingView::HorizontalScrollBar_OnUserScrolled)
		]

		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.Padding(FMargin(0.0f, 0.0f, 2.0f, 0.0f))
		[
			SAssignNew(VerticalScrollBar, SScrollBar)
			.Orientation(Orient_Vertical)
			.AlwaysShowScrollbar(false)
			.Visibility(EVisibility::Visible)
			.OnUserScrolled(this, &SBaseTimingView::VerticalScrollBar_OnUserScrolled)
		]

		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.Padding(FMargin(0.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Left)
			.FillWidth(1.0f)
			[
				LeftToolbar.MakeWidget()
			]
			+ SHorizontalBox::Slot()
			.HAlign(HAlign_Right)
			.AutoWidth()
			[
				RightToolbar.MakeWidget()
			]
		]

		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(0.0f))
		[
			ExtensionOverlay.ToSharedRef()
		]
	];

	UpdateHorizontalScrollBar();
	UpdateVerticalScrollBar();

	BindCommands();

	// RegisterNomadTabSpawner replaces a spawner with the same id, and the destructor unregisters the id,
	// so the id must not be shared with another live view. A view named None always gets a suffix.
	const FString QuickFindTabIdBase = TEXT("InsightsQuickFind_") + ViewName.ToString();
	QuickFindTabId = FName(QuickFindTabIdBase);
	if (ViewName.IsNone() || FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId))
	{
		int32 Suffix = 1;
		do
		{
			QuickFindTabId = FName(FString::Printf(TEXT("%s_%d"), *QuickFindTabIdBase, Suffix++));
		}
		while (FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId));
	}
	FTabSpawnerEntry& TabSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(QuickFindTabId,
		FOnSpawnTab::CreateSP(this, &SBaseTimingView::SpawnQuickFindTab),
		FCanSpawnTab::CreateSP(this, &SBaseTimingView::CanSpawnQuickFindTab))
		.SetDisplayName(LOCTEXT("QuickFindTabTitle", "Quick Find"))
		.SetMenuType(ETabSpawnerMenuType::Hidden)
		.SetIcon(FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.Find"));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::Reset(bool bIsFirstReset)
{
	LLM_SCOPE_BYTAG(Insights);

	if (!bIsFirstReset)
	{
		for (Timing::ITimingViewExtender* Extender : GetExtenders())
		{
			if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
			{
				Extender->OnEndSession(*this);
			}
		}
	}

	FSettings Settings;
	LoadSettings(Settings);

	//////////////////////////////////////////////////

	Viewport.Reset();

	if (IsAutoHideEmptyTracksEnabled() != Settings.bAutoHideEmptyTracks)
	{
		ToggleAutoHideEmptyTracks();
	}

	Viewport.SetScaleX(100.0 / FMath::Clamp(Settings.DefaultZoomLevel, 0.00000001, 3600.0));

	//////////////////////////////////////////////////

	for (auto& KV : AllTracks)
	{
		KV.Value->SetLocation(ETimingTrackLocation::None);
	}

	AllTracks.Reset();
	TopDockedTracks.Reset();
	BottomDockedTracks.Reset();
	ScrollableTracks.Reset();
	ForegroundTracks.Reset();

	bScrollableTracksOrderIsDirty = false;

	FTimingEventsTrack::bUseDownSampling = true;

	//////////////////////////////////////////////////

	TimeRulerTrack->Reset();
	AddTopDockedTrack(TimeRulerTrack);
	TimeRulerTrack->AddTimeMarker(DefaultTimeMarker);
	SetTimeMarker(std::numeric_limits<double>::infinity());

	AddDefaultTracks();

	//////////////////////////////////////////////////

	ExtensionOverlay->ClearChildren();

	//////////////////////////////////////////////////

	MousePosition = FVector2D::ZeroVector;

	MousePositionOnButtonDown = FVector2D::ZeroVector;
	ViewportStartTimeOnButtonDown = 0.0;
	ViewportScrollPosYOnButtonDown = 0.0f;

	MousePositionOnButtonUp = FVector2D::ZeroVector;

	LastScrollPosY = 0.0f;

	bIsLMB_Pressed = false;
	bIsRMB_Pressed = false;

	bIsSpaceBarKeyPressed = false;
	bIsDragging = false;

	bAutoScroll = Settings.bAutoScroll;
	AutoScrollFrameAlignment = Settings.AutoScrollFrameAlignment;
	AutoScrollViewportOffsetPercent = Settings.AutoScrollViewportOffsetPercent;
	AutoScrollMinDelay = Settings.AutoScrollMinDelay;
	LastAutoScrollTime = 0;

	bIsPanning = false;
	bAllowPanningOnScreenEdges = Settings.bAllowPanningOnScreenEdges;
	DPIScaleFactor = 1.0f;
	EdgeFrameCountX = 0;
	EdgeFrameCountY = 0;
	PanningMode = EPanningMode::None;

	OverscrollLeft = 0.0f;
	OverscrollRight = 0.0f;
	OverscrollTop = 0.0f;
	OverscrollBottom = 0.0f;

	bIsSmoothZoomingEnabled = Settings.bSmoothZooming;
	bIsAutoZooming = false;
	ZoomOriginScaleX = 0.0;
	ZoomTargetScaleX = 0.0;
	ZoomFixedX = 0.0f;

	bIsSelecting = false;
	SelectionStartTime = 0.0;
	SelectionEndTime = 0.0;
	RaiseSelectionChanged();

	if (HoveredTrack.IsValid())
	{
		HoveredTrack.Reset();
		OnHoveredTrackChangedDelegate.Broadcast(HoveredTrack);
	}
	if (HoveredEvent.IsValid())
	{
		HoveredEvent.Reset();
		OnHoveredEventChangedDelegate.Broadcast(HoveredEvent);
	}

	if (SelectedTrack.IsValid())
	{
		SelectedTrack.Reset();
		OnSelectedTrackChangedDelegate.Broadcast(SelectedTrack);
	}
	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}

	if (TimingEventFilter.IsValid())
	{
		TimingEventFilter.Reset();
	}

	bPreventThrottling = false;

	Tooltip.Reset();

	LastSelectionType = ESelectionType::None;

	bAutoNavToFirstData = true;
	bKeepAutoNavPosition = false;
	AutoNavTargetStartTime = 0.0;
	AutoNavAccumTime = AutoNavPollingInterval;

	bDrawTopSeparatorLine = false;
	bDrawBottomSeparatorLine = false;

	//////////////////////////////////////////////////

	PreUpdateTracksDurationHistory.Reset();
	PreUpdateTracksDurationHistory.AddValue(0);
	UpdateTracksDurationHistory.Reset();
	UpdateTracksDurationHistory.AddValue(0);
	PostUpdateTracksDurationHistory.Reset();
	PostUpdateTracksDurationHistory.AddValue(0);
	TickDurationHistory.Reset();
	TickDurationHistory.AddValue(0);
	PreDrawTracksDurationHistory.Reset();
	PreDrawTracksDurationHistory.AddValue(0);
	DrawTracksDurationHistory.Reset();
	DrawTracksDurationHistory.AddValue(0);
	PostDrawTracksDurationHistory.Reset();
	PostDrawTracksDurationHistory.AddValue(0);
	OnPaintDeltaTimeHistory.Reset();
	OnPaintDeltaTimeHistory.AddValue(0);
	LastOnPaintTime = FPlatformTime::Cycles64();

	//////////////////////////////////////////////////

	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->OnBeginSession(*this);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	FStopwatch TickStopwatch;
	TickStopwatch.Start();

	LLM_SCOPE_BYTAG(Insights);

	//////////////////////////////////////////////////

	UpdateFilters();

	Tooltip.SetFontScale(AllottedGeometry.Scale);

	bPreventThrottling = false;

	UpdateOverscroll(InDeltaTime);

	const float ViewWidth = static_cast<float>(AllottedGeometry.GetLocalSize().X);
	const float ViewHeight = static_cast<float>(AllottedGeometry.GetLocalSize().Y);

	//////////////////////////////////////////////////
	// Update viewport.

	constexpr float ToolbarHeight = 32.0f;
	constexpr float HorizontalScrollBarHeight = 12.0f;

	Viewport.SetPosY(ToolbarHeight);
	Viewport.UpdateSize(FMath::RoundToFloat(ViewWidth), FMath::RoundToFloat(ViewHeight) - Viewport.GetPosY() - HorizontalScrollBarHeight);

	UpdateAutoZooming(static_cast<double>(InDeltaTime));

	SnapToHorizontalScrollLimits();

	//////////////////////////////////////////////////

	TSharedPtr<const TraceServices::IAnalysisSession> Session = GetAnalysisSession();

	// Check the analysis session time.
	UpdateSessionTime(Session);

	UpdateAutoScroll();

	UpdateAutoNavToFirstData(Session, InDeltaTime);

	// Tick plugin extenders.
	// Each extender can add/remove tracks and/or change order of tracks.
	TickExtenders(Session, InCurrentTime, InDeltaTime);

	// Animate the (vertical) layout transition (i.e. compact mode <-> normal mode).
	Viewport.UpdateLayout();

	TimeRulerTrack->SetSelection(bIsSelecting, SelectionStartTime, SelectionEndTime);

	//////////////////////////////////////////////////

	class FTimingTrackUpdateContext : public ITimingTrackUpdateContext
	{
	public:
		explicit FTimingTrackUpdateContext(SBaseTimingView* InTimingView, const FGeometry& InGeometry, double InCurrentTime, float InDeltaTime)
			: TimingView(InTimingView)
			, Geometry(InGeometry)
			, CurrentTime(InCurrentTime)
			, DeltaTime(InDeltaTime)
		{}

		virtual const FGeometry& GetGeometry() const override { return Geometry; }
		virtual const FTimingTrackViewport& GetViewport() const override { return TimingView->GetViewport(); }
		virtual const FVector2D& GetMousePosition() const override { return TimingView->GetMousePosition(); }
		virtual const TSharedPtr<const ITimingEvent> GetHoveredEvent() const override { return TimingView->GetHoveredEvent(); }
		virtual const TSharedPtr<const ITimingEvent> GetSelectedEvent() const override { return TimingView->GetSelectedEvent(); }
		virtual const TSharedPtr<ITimingEventFilter> GetEventFilter() const override { return TimingView->GetEventFilter(); }
		virtual const TArray<TUniquePtr<ITimingEventRelation>>& GetCurrentRelations() const override { return TimingView->GetCurrentRelations(); }
		virtual double GetCurrentTime() const override { return CurrentTime; }
		virtual float GetDeltaTime() const override { return DeltaTime; }

	public:
		SBaseTimingView* TimingView;
		const FGeometry& Geometry;
		double CurrentTime;
		float DeltaTime;
	};

	FTimingTrackUpdateContext UpdateContext(this, AllottedGeometry, InCurrentTime, InDeltaTime);

	//////////////////////////////////////////////////

	// Pre-Update.
	// The tracks needs to update their size.
	PreUpdateTracks(UpdateContext);

	const bool bScrollHeightChanged = UpdateTracksLayout(HorizontalScrollBarHeight);

	PositionScrollableTracksAndPinSelectedTrack();

	BringDelayedVisibleTrackIntoView();

	SnapToVerticalScrollLimits(bScrollHeightChanged);

	LastScrollPosY = Viewport.GetScrollPosY();

	// At this point it is assumed all tracks have proper position and size.
	// Update.
	UpdateTracks(UpdateContext);

	// Post-Update.
	PostUpdateTracks(UpdateContext);

	//////////////////////////////////////////////////

	Tooltip.Update();

	if (!MousePosition.IsZero())
	{
		constexpr float VerticalScrollBarWidth = 12.0f;
		const float ToolTipMinX = 0.0f;
		const float ToolTipMaxX = Viewport.GetWidth() - VerticalScrollBarWidth;
		const float ToolTipMinY = Viewport.GetPosY();
		const float ToolTipMaxY = Viewport.GetPosY() + Viewport.GetHeight();
		Tooltip.SetPosition(MousePosition, ToolTipMinX, ToolTipMaxX, ToolTipMinY, ToolTipMaxY);
	}

	//////////////////////////////////////////////////

	// Update "hovered" and "selected" flags for all visible tracks.
	//TODO: Move this before PreUpdate (so a track could adjust its size based on hovered/selected flags).
	UpdateTracksHoveredAndSelectedFlags();

	Viewport.ResetDirtyFlags();

	if (bBringSelectedEventIntoViewVerticallyOnNextTick)
	{
		if (SelectedEvent.IsValid() &&
			SelectedEvent->GetTrack()->GetLocation() == ETimingTrackLocation::Scrollable)
		{
			BringScrollableTrackIntoView(*SelectedEvent->GetTrack());
		}

		bBringSelectedEventIntoViewVerticallyOnNextTick = false;
	}

	//////////////////////////////////////////////////

	TickStopwatch.Stop();
	TickDurationHistory.AddValue(TickStopwatch.AccumulatedTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateOverscroll(float InDeltaTime)
{
	constexpr float OverscrollFadeSpeed = 2.0f;
	if (OverscrollLeft > 0.0f)
	{
		OverscrollLeft = FMath::Max(0.0f, OverscrollLeft - InDeltaTime * OverscrollFadeSpeed);
	}
	if (OverscrollRight > 0.0f)
	{
		OverscrollRight = FMath::Max(0.0f, OverscrollRight - InDeltaTime * OverscrollFadeSpeed);
	}
	if (OverscrollTop > 0.0f)
	{
		OverscrollTop = FMath::Max(0.0f, OverscrollTop - InDeltaTime * OverscrollFadeSpeed);
	}
	if (OverscrollBottom > 0.0f)
	{
		OverscrollBottom = FMath::Max(0.0f, OverscrollBottom - InDeltaTime * OverscrollFadeSpeed);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SnapToHorizontalScrollLimits()
{
	// Release the one-time auto-navigation hold (see bAutoNavToFirstData) once either the
	// target position is within the normal horizontal scroll limits or the user has moved the viewport horizontally
	if (bKeepAutoNavPosition)
	{
		double MinT, MaxT;
		Viewport.GetHorizontalScrollLimits(MinT, MaxT);
		const double CurrentStartTime = Viewport.GetStartTime();
		const double OnePixelInTime = 1.0 / Viewport.GetScaleX();
		const bool bUserMovedView = !FMath::IsNearlyEqual(CurrentStartTime, AutoNavTargetStartTime, OnePixelInTime);
		const bool bWithinLimits = CurrentStartTime >= MinT && CurrentStartTime <= MaxT;
		if (bUserMovedView || bWithinLimits)
		{
			bKeepAutoNavPosition = false;
		}
	}

	if (!bIsPanning && !bAutoScroll && !bKeepAutoNavPosition && !bIsAutoZooming)
	{
		// Elastic snap to horizontal time limits.
		if (Viewport.EnforceHorizontalScrollLimits(0.5)) // 0.5 is the interpolation factor
		{
			UpdateHorizontalScrollBar();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateSessionTime(const TSharedPtr<const TraceServices::IAnalysisSession>& Session)
{
	if (Session)
	{
		double SessionTime = 0.0;
		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
			SessionTime = Session->GetDurationSeconds();
		}

		// Check if horizontal scroll area has changed.
		if (SessionTime > Viewport.GetMaxValidTime() &&
			SessionTime != DBL_MAX &&
			SessionTime != std::numeric_limits<double>::infinity())
		{
			const double PreviousSessionTime = Viewport.GetMaxValidTime();
			if ((PreviousSessionTime >= Viewport.GetStartTime() && PreviousSessionTime <= Viewport.GetEndTime()) ||
				(SessionTime >= Viewport.GetStartTime() && SessionTime <= Viewport.GetEndTime()))
			{
				Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::HClippedSessionTimeChanged);
			}

			Viewport.SetMaxValidTime(SessionTime);
			UpdateHorizontalScrollBar();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateAutoScroll()
{
	if (bIsPanning)
	{
		// Disable auto-scroll if user starts panning manually.
		SetAutoScroll(false);
	}

	if (bAutoScroll)
	{
		const uint64 CurrentTime = FPlatformTime::Cycles64();
		if (static_cast<double>(CurrentTime - LastAutoScrollTime) * FPlatformTime::GetSecondsPerCycle64() > AutoScrollMinDelay)
		{
			ApplyAutoScroll();
			LastAutoScrollTime = CurrentTime;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateAutoNavToFirstData(const TSharedPtr<const TraceServices::IAnalysisSession>& Session, float InDeltaTime)
{
	if (bAutoNavToFirstData)
	{
		if (!ShouldAutoNavigateToFirstData() || bAutoScroll)
		{
			bAutoNavToFirstData = false;
		}
		else if (Session.IsValid())
		{
			AutoNavAccumTime += InDeltaTime;
			if (AutoNavAccumTime > AutoNavPollingInterval)
			{
				AutoNavAccumTime = 0.0;

				constexpr double SearchStartTime = 20.0;
				double SearchEndTime = 0.0;
				{
					TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());
					SearchEndTime = Session->GetDurationSeconds();
				}

				double FirstEventStart = std::numeric_limits<double>::max();
				for (auto& Entry : AllTracks)
				{
					TSharedPtr<FBaseTimingTrack>& Track = Entry.Value;
					if (Track->IsVisible())
					{
						const TSharedPtr<const ITimingEvent> FoundEvent = Track->SearchEvent(FTimingEventSearchParameters(SearchStartTime, SearchEndTime, ETimingEventSearchFlags::StopAtFirstMatch));
						if (FoundEvent)
						{
							FirstEventStart = FMath::Min(FoundEvent->GetStartTime(), FirstEventStart);
						}
					}
				}

				if (FirstEventStart < std::numeric_limits<double>::max())
				{
					bAutoNavToFirstData = false;
					constexpr double MinValueToNav = 30.0;
					constexpr double EmptyTimeToShow = 5.0;
					if (FirstEventStart > MinValueToNav)
					{
						CancelAutoZooming();
						ScrollAtTime(FirstEventStart - EmptyTimeToShow);
						// Hold this position against the elastic scroll-limit snapping until the analyzed
						// session grows enough to keep it on screen or the user moves the view.
						bKeepAutoNavPosition = true;
						AutoNavTargetStartTime = Viewport.GetStartTime();
					}
				}
				else if (Session->IsAnalysisComplete())
				{
					bAutoNavToFirstData = false;
				}
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::TickExtenders(const TSharedPtr<const TraceServices::IAnalysisSession>& Session, double InCurrentTime, float InDeltaTime)
{
	Timing::FTimingViewExtenderTickParams TickParams(*this, Session.Get());
	TickParams.DeltaTime = InDeltaTime;
	TickParams.CurrentTime = InCurrentTime;

	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			if (Session)
			{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
				Extender->Tick(*this, *Session.Get());
PRAGMA_ENABLE_DEPRECATION_WARNINGS
			}
			// New Tick version.
			Extender->Tick(TickParams);
		}
	}

	if (Session)
	{
		// Re-sort now (if we need to).
		UpdateScrollableTracksOrder();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PreUpdateTracks(const ITimingTrackUpdateContext& UpdateContext)
{
	FStopwatch PreUpdateTracksStopwatch;
	PreUpdateTracksStopwatch.Start();

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PreUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PreUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PreUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PreUpdate(UpdateContext);
		}
	}

	PreUpdateTracksStopwatch.Stop();
	PreUpdateTracksDurationHistory.AddValue(PreUpdateTracksStopwatch.AccumulatedTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::UpdateTracksLayout(float HorizontalScrollBarHeight)
{
	// Update Y position for the visible top docked tracks.
	// Compute the total height of top docked areas.

	int32 NumVisibleTopDockedTracks = 0;
	float TopOffset = 0.0f;
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		SetTrackPosY(*TrackPtr, Viewport.GetPosY() + TopOffset);
		if (TrackPtr->IsVisible())
		{
			TopOffset += TrackPtr->GetHeight();
			NumVisibleTopDockedTracks++;
		}
	}
	if (NumVisibleTopDockedTracks > 0)
	{
		bDrawTopSeparatorLine = true;
		TopOffset += 2.0f;
	}
	else
	{
		bDrawTopSeparatorLine = false;
	}
	Viewport.SetTopOffset(TopOffset);

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Update Y position for the visible bottom docked tracks.
	// Compute the total height of bottom docked areas.

	float BottomOffset = 0.0f;
	int32 NumVisibleBottomDockedTracks = 0;
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			BottomOffset += TrackPtr->GetHeight();
			NumVisibleBottomDockedTracks++;
		}
	}
	if (NumVisibleBottomDockedTracks > 0)
	{
		BottomOffset += 2.0f;
		if (Viewport.GetTopOffset() + BottomOffset > Viewport.GetHeight())
		{
			BottomOffset = Viewport.GetHeight() - Viewport.GetTopOffset();
		}
		float BottomDockedTrackPosY = Viewport.GetPosY() + Viewport.GetHeight() - BottomOffset + 2.0f;
		for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
		{
			SetTrackPosY(*TrackPtr, BottomDockedTrackPosY);
			if (TrackPtr->IsVisible())
			{
				BottomDockedTrackPosY += TrackPtr->GetHeight();
			}
		}
	}
	bDrawBottomSeparatorLine = (BottomOffset > 0.0f);
	Viewport.SetBottomOffset(BottomOffset);

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Compute the total height of visible scrollable tracks.

	float ScrollHeight = 0.0f;
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			ScrollHeight += TrackPtr->GetHeight();
		}
	}
	ScrollHeight += 1.0f; // allow 1 pixel at the bottom (for last horizontal line)

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Check if vertical scroll area has changed.

	bool bScrollHeightChanged = false;
	if (ScrollHeight != Viewport.GetScrollHeight())
	{
		bScrollHeightChanged = true;
		Viewport.SetScrollHeight(ScrollHeight);
		UpdateVerticalScrollBar();
	}

	// Set the VerticalScrollBar padding so it is limited to the scrollable area.
	VerticalScrollBar->SetPadding(FMargin(0.0f, Viewport.GetPosY() + TopOffset + 2.0f, 0.0f, BottomOffset + HorizontalScrollBarHeight));

	return bScrollHeightChanged;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PositionScrollableTracksAndPinSelectedTrack()
{
	TSharedPtr<FBaseTimingTrack> PinnedTrack;
	float InitialPinnedTrackPosY = 0.0f;
	if (SelectedTrack.IsValid() && SelectedTrack->IsVisible() && DelayedVisibleTrackCounter <= 0)
	{
		if (ScrollableTracks.Contains(SelectedTrack))
		{
			PinnedTrack = SelectedTrack;
			InitialPinnedTrackPosY = PinnedTrack->GetPosY();
		}
	}

	// Update the Y position for visible scrollable tracks.
	UpdatePositionForScrollableTracks();

	// The selected track will be pinned (keeps Y pos fixed unless user scrolls vertically).
	if (PinnedTrack.IsValid())
	{
		const float InitialScrollPosY = Viewport.GetScrollPosY();
		const float AdjustmentDY = LastScrollPosY - InitialScrollPosY + InitialPinnedTrackPosY - PinnedTrack->GetPosY();
		const float NewScrollPosY = InitialScrollPosY - AdjustmentDY;
		if (!FMath::IsNearlyZero(AdjustmentDY, 0.5f))
		{
			ViewportScrollPosYOnButtonDown -= AdjustmentDY;
			ScrollAtPosY(NewScrollPosY);
			UpdatePositionForScrollableTracks();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BringDelayedVisibleTrackIntoView()
{
	// Force the DelayedVisibleTrack to be visible.
	if (DelayedVisibleTrackCounter > 0)
	{
		if (DelayedVisibleTrack.IsValid() &&
			DelayedVisibleTrack->IsVisible() &&
			DelayedVisibleTrack->GetLocation() == ETimingTrackLocation::Scrollable)
		{
			float PreviousScrollPosY = Viewport.GetScrollPosY();

			// Try to bring into view the entire track (with 10% top/bottom margins).
			const float TrackHeight = DelayedVisibleTrack->GetHeight();
			const float TopScrollY = DelayedVisibleTrack->GetPosY() + Viewport.GetScrollPosY() - Viewport.GetTopOffset() - Viewport.GetPosY();
			const float ScrollableAreaHeight = Viewport.GetScrollableAreaHeight();
			BringIntoViewY(TopScrollY - ScrollableAreaHeight * 0.1f, TopScrollY + TrackHeight + ScrollableAreaHeight * 0.2f);

			// Try to bring into view the entire track.
			BringIntoViewY(TopScrollY, TopScrollY + TrackHeight);

			if (DelayedVisibleTrackLaneDepth >= 0)
			{
				// Try to bring into view only the lane at specified depth (with 10% top/bottom margins).
				const float LaneHeight = Viewport.GetLayout().EventH + Viewport.GetLayout().EventDY;
				const float ScrollY = TopScrollY + float(DelayedVisibleTrackLaneDepth) * LaneHeight;
				BringIntoViewY(ScrollY - ScrollableAreaHeight * 0.1f, ScrollY + LaneHeight + ScrollableAreaHeight * 0.2f);
			}

			UpdatePositionForScrollableTracks();

			if (FMath::IsNearlyZero(Viewport.GetScrollPosY() - PreviousScrollPosY, 0.5f) &&
				FMath::IsNearlyZero(Viewport.GetScrollHeight() - DelayedVisibleTrackLastScrollHeight, 0.5f))
			{
				if (--DelayedVisibleTrackCounter == 0)
				{
					DelayedVisibleTrack.Reset();
				}
			}
			else
			{
				DelayedVisibleTrackCounter = 3;
				DelayedVisibleTrackLastScrollHeight = Viewport.GetScrollHeight();
			}
		}
		else
		{
			DelayedVisibleTrack.Reset();
			DelayedVisibleTrackCounter = 0;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SnapToVerticalScrollLimits(bool bScrollHeightChanged)
{
	// Elastic snap to vertical scroll limits.
	if (!bIsPanning && DelayedVisibleTrackCounter <= 0)
	{
		const float DY = Viewport.GetScrollHeight() - Viewport.GetScrollableAreaHeight();
		const float MinY = FMath::Min(DY, 0.0f);
		const float MaxY = DY - MinY;

		float ScrollPosY = Viewport.GetScrollPosY();

		if (ScrollPosY < MinY)
		{
			if (bScrollHeightChanged || Viewport.IsDirty(ETimingTrackViewportDirtyFlags::VLayoutChanged))
			{
				ScrollPosY = MinY;
			}
			else
			{
				constexpr float U = 0.5f;
				ScrollPosY = ScrollPosY * U + (1.0f - U) * MinY;
				if (FMath::IsNearlyEqual(ScrollPosY, MinY, 0.5f))
				{
					ScrollPosY = MinY;
				}
			}
		}
		else if (ScrollPosY > MaxY)
		{
			if (bScrollHeightChanged || Viewport.IsDirty(ETimingTrackViewportDirtyFlags::VLayoutChanged))
			{
				ScrollPosY = MaxY;
			}
			else
			{
				constexpr float U = 0.5f;
				ScrollPosY = ScrollPosY * U + (1.0f - U) * MaxY;
				if (FMath::IsNearlyEqual(ScrollPosY, MaxY, 0.5f))
				{
					ScrollPosY = MaxY;
				}
			}
			if (ScrollPosY < MinY)
			{
				ScrollPosY = MinY;
			}
		}

		if (ScrollPosY != Viewport.GetScrollPosY())
		{
			ScrollAtPosY(ScrollPosY);
			UpdatePositionForScrollableTracks();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateTracks(const ITimingTrackUpdateContext& UpdateContext)
{
	FStopwatch UpdateTracksStopwatch;
	UpdateTracksStopwatch.Start();

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->Update(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->Update(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->Update(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->Update(UpdateContext);
		}
	}

	UpdateTracksStopwatch.Stop();
	UpdateTracksDurationHistory.AddValue(UpdateTracksStopwatch.AccumulatedTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PostUpdateTracks(const ITimingTrackUpdateContext& UpdateContext)
{
	FStopwatch PostUpdateTracksStopwatch;
	PostUpdateTracksStopwatch.Start();

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PostUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PostUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PostUpdate(UpdateContext);
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->PostUpdate(UpdateContext);
		}
	}

	PostUpdateTracksStopwatch.Stop();
	PostUpdateTracksDurationHistory.AddValue(PostUpdateTracksStopwatch.AccumulatedTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateTracksHoveredAndSelectedFlags()
{
	// Reset hovered/selected flags for all tracks.
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->SetHoveredState(false);
			TrackPtr->SetSelectedFlag(false);
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->SetHoveredState(false);
			TrackPtr->SetSelectedFlag(false);
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->SetHoveredState(false);
			TrackPtr->SetSelectedFlag(false);
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			TrackPtr->SetHoveredState(false);
			TrackPtr->SetSelectedFlag(false);
		}
	}

	// Set the hovered flag for the actual hovered track, if any.
	if (HoveredTrack.IsValid())
	{
		HoveredTrack->SetHoveredState(true);
	}

	// Set the selected flag for the actual selected track, if any.
	if (SelectedTrack.IsValid())
	{
		SelectedTrack->SetSelectedFlag(true);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdatePositionForScrollableTracks()
{
	// Update the Y position for the visible scrollable tracks.
	float ScrollableTrackPosY = Viewport.GetPosY() + Viewport.GetTopOffset() - Viewport.GetScrollPosY();
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		SetTrackPosY(*TrackPtr, ScrollableTrackPosY);
		if (TrackPtr->IsVisible())
		{
			ScrollableTrackPosY += TrackPtr->GetHeight();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetTrackPosY(FBaseTimingTrack& Track, float TrackPosY) const
{
	Track.SetPosY(TrackPosY);
	Track.UpdateChildTracksPosY(Viewport.GetLayout());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

int32 SBaseTimingView::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	FStopwatch Stopwatch;
	Stopwatch.Start();

	const bool bEnabled = ShouldBeEnabled(bParentEnabled);
	const ESlateDrawEffect DrawEffects = bEnabled ? ESlateDrawEffect::None : ESlateDrawEffect::DisabledEffect;
	FDrawContext DrawContext(AllottedGeometry, MyCullingRect, InWidgetStyle, DrawEffects, OutDrawElements, LayerId);

	const TSharedRef<FSlateFontMeasure> FontMeasureService = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const float FontScale = AllottedGeometry.Scale;

	const float ViewWidth = static_cast<float>(AllottedGeometry.GetLocalSize().X);
	const float ViewHeight = static_cast<float>(AllottedGeometry.GetLocalSize().Y);

	////////////////////////////////////////////////////////////////////////////////////////////////////

	class FTimingTrackDrawContext : public ITimingTrackDrawContext
	{
	public:
		explicit FTimingTrackDrawContext(const SBaseTimingView* InTimingView, FDrawContext& InDrawContext, const FTimingViewDrawHelper& InHelper)
			: TimingView(InTimingView)
			, DrawContext(InDrawContext)
			, Helper(InHelper)
		{}

		virtual const FTimingTrackViewport& GetViewport() const override { return TimingView->GetViewport(); }
		virtual const FVector2D& GetMousePosition() const override { return TimingView->GetMousePosition(); }
		virtual const TSharedPtr<const ITimingEvent> GetHoveredEvent() const override { return TimingView->GetHoveredEvent(); }
		virtual const TSharedPtr<const ITimingEvent> GetSelectedEvent() const override { return TimingView->GetSelectedEvent(); }
		virtual const TSharedPtr<ITimingEventFilter> GetEventFilter() const override { return TimingView->GetEventFilter(); }
		virtual FDrawContext& GetDrawContext() const override { return DrawContext; }
		virtual const ITimingViewDrawHelper& GetHelper() const override { return Helper; }

	public:
		const SBaseTimingView* TimingView;
		FDrawContext& DrawContext;
		const FTimingViewDrawHelper& Helper;
	};

	FTimingViewDrawHelper Helper(DrawContext, Viewport);
	FTimingTrackDrawContext TimingDrawContext(this, DrawContext, Helper);

	////////////////////////////////////////////////////////////////////////////////////////////////////

	// Draw background.
	Helper.DrawBackground();

	//////////////////////////////////////////////////
	// Pre-Draw
	{
		FStopwatch PreDrawTracksStopwatch;
		PreDrawTracksStopwatch.Start();

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PreDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PreDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PreDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PreDraw(TimingDrawContext);
			}
		}

		PreDrawTracksStopwatch.Stop();
		PreDrawTracksDurationHistory.AddValue(PreDrawTracksStopwatch.AccumulatedTime);
	}

	const FVector2f Position = FVector2f(AllottedGeometry.GetAbsolutePosition());
	const float Scale = AllottedGeometry.GetAccumulatedLayoutTransform().GetScale();

	//////////////////////////////////////////////////
	// Draw
	{
		FStopwatch DrawTracksStopwatch;
		DrawTracksStopwatch.Start();

		Helper.BeginDrawTracks();

		// Draw the scrollable tracks.
		{
			const float TopY = Viewport.GetPosY() + Viewport.GetTopOffset();
			const float BottomY = Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset();

			{
				const float L = Position.X;
				const float R = Position.X + Viewport.GetWidth() * Scale;
				const float T = Position.Y + TopY * Scale;
				const float B = Position.Y + BottomY * Scale;
				const FSlateClippingZone ClipZone(FSlateRect(L, T, R, B));
				DrawContext.ElementList.PushClip(ClipZone);
			}

			for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
			{
				if (TrackPtr->IsVisible())
				{
					if (TrackPtr->GetPosY() + TrackPtr->GetHeight() <= TopY)
					{
						continue;
					}
					if (TrackPtr->GetPosY() >= BottomY)
					{
						break;
					}
					TrackPtr->Draw(TimingDrawContext);
				}
			}

			// Draw relations between scrollable tracks.
			const FTimingViewDrawHelper& TimingHelper = *static_cast<const FTimingViewDrawHelper*>(&TimingDrawContext.GetHelper());
			TimingHelper.DrawRelations(CurrentRelations, ITimingEventRelation::EDrawFilter::BetweenScrollableTracks);

			DrawContext.ElementList.PopClip();
		}

		// Draw the top docked tracks.
		{
			const float TopY = Viewport.GetPosY();
			const float BottomY = Viewport.GetPosY() + Viewport.GetTopOffset();

			{
				const float L = Position.X;
				const float R = Position.X + Viewport.GetWidth() * Scale;
				const float T = Position.Y + TopY * Scale;
				const float B = Position.Y + BottomY * Scale;
				const FSlateClippingZone ClipZone(FSlateRect(L, T, R, B));
				DrawContext.ElementList.PushClip(ClipZone);
			}

			for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
			{
				if (TrackPtr->IsVisible())
				{
					TrackPtr->Draw(TimingDrawContext);
				}
			}

			if (bDrawTopSeparatorLine)
			{
				// Draw separator line between top docked tracks and scrollable tracks.
				DrawContext.DrawBox(0.0f, BottomY - 2.0f, Viewport.GetWidth(), 2.0f, WhiteBrush, FLinearColor(0.01f, 0.01f, 0.01f, 1.0f));
				++DrawContext.LayerId;
			}

			DrawContext.ElementList.PopClip();
		}

		// Draw the bottom docked tracks.
		{
			const float TopY = Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset();
			const float BottomY = Viewport.GetPosY() + Viewport.GetHeight();

			{
				const float L = Position.X;
				const float R = Position.X + Viewport.GetWidth() * Scale;
				const float T = Position.Y + TopY * Scale;
				const float B = Position.Y + BottomY * Scale;
				const FSlateClippingZone ClipZone(FSlateRect(L, T, R, B));
				DrawContext.ElementList.PushClip(ClipZone);
			}

			for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
			{
				if (TrackPtr->IsVisible())
				{
					TrackPtr->Draw(TimingDrawContext);
				}
			}

			if (bDrawBottomSeparatorLine)
			{
				// Draw separator line between top docked tracks and scrollable tracks.
				DrawContext.DrawBox(0.0f, TopY, Viewport.GetWidth(), 2.0f, WhiteBrush, FLinearColor(0.01f, 0.01f, 0.01f, 1.0f));
				++DrawContext.LayerId;
			}

			DrawContext.ElementList.PopClip();
		}

		// Draw the foreground tracks.
		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->Draw(TimingDrawContext);
			}
		}

		Helper.EndDrawTracks();

		DrawTracksStopwatch.Stop();
		DrawTracksDurationHistory.AddValue(DrawTracksStopwatch.AccumulatedTime);
	}

	//////////////////////////////////////////////////
	// Draw the selected and/or hovered event.

	if (ITimingEvent::AreValidAndEquals(SelectedEvent, HoveredEvent))
	{
		const TSharedRef<const FBaseTimingTrack> TrackPtr = SelectedEvent->GetTrack();

		// Highlight the selected and hovered timing event (if any).
		if (TrackPtr->IsVisible())
		{
			SelectedEvent->GetTrack()->DrawEvent(TimingDrawContext, *SelectedEvent, EDrawEventMode::SelectedAndHovered);
		}
	}
	else
	{
		// Highlight the selected timing event (if any).
		if (SelectedEvent.IsValid())
		{
			const TSharedRef<const FBaseTimingTrack> TrackPtr = SelectedEvent->GetTrack();
			if (TrackPtr->IsVisible())
			{
				SelectedEvent->GetTrack()->DrawEvent(TimingDrawContext, *SelectedEvent, EDrawEventMode::Selected);
			}
		}

		// Highlight the hovered timing event (if any).
		if (HoveredEvent.IsValid())
		{
			const TSharedRef<const FBaseTimingTrack> TrackPtr = HoveredEvent->GetTrack();
			if (TrackPtr->IsVisible())
			{
				HoveredEvent->GetTrack()->DrawEvent(TimingDrawContext, *HoveredEvent, EDrawEventMode::Hovered);
			}
		}
	}

	// Draw the time range selection.
	FDrawHelpers::DrawTimeRangeSelection(DrawContext, Viewport, SelectionStartTime, SelectionEndTime, WhiteBrush, MainFont);

	//////////////////////////////////////////////////
	// Post-Draw
	{
		FStopwatch PostDrawTracksStopwatch;
		PostDrawTracksStopwatch.Start();

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PostDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PostDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PostDraw(TimingDrawContext);
			}
		}

		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
		{
			if (TrackPtr->IsVisible())
			{
				TrackPtr->PostDraw(TimingDrawContext);
			}
		}

		PostDrawTracksStopwatch.Stop();
		PostDrawTracksDurationHistory.AddValue(PostDrawTracksStopwatch.AccumulatedTime);
	}

	//////////////////////////////////////////////////
	// Draw relations between docked tracks.
	{
		bool bIsClipZoneSet = false;
		if (GraphTrack.IsValid() &&
			GraphTrack->IsVisible() &&
			GraphTrack->GetLocation() == ETimingTrackLocation::TopDocked)
		{
			// Avoid overlapping the Main Graph track (when top docked).
			const float TopY = GraphTrack->GetPosY() + GraphTrack->GetHeight();
			const float BottomY = Viewport.GetPosY() + Viewport.GetHeight();

			const float L = Position.X;
			const float R = Position.X + Viewport.GetWidth() * Scale;
			const float T = Position.Y + TopY * Scale;
			const float B = Position.Y + BottomY * Scale;
			const FSlateClippingZone ClipZone(FSlateRect(L, T, R, B));
			DrawContext.ElementList.PushClip(ClipZone);
			bIsClipZoneSet = true;
		}

		const FTimingViewDrawHelper& TimingHelper = *static_cast<const FTimingViewDrawHelper*>(&TimingDrawContext.GetHelper());
		TimingHelper.DrawRelations(CurrentRelations, ITimingEventRelation::EDrawFilter::BetweenDockedTracks);

		if (bIsClipZoneSet)
		{
			DrawContext.ElementList.PopClip();
		}
	}
	//////////////////////////////////////////////////

	// Draw tooltip with info about hovered event.
	Tooltip.Draw(DrawContext);

	const FLinearColor BackgroundColor = FSlateColor(EStyleColor::Panel).GetSpecifiedColor();

	// Fill the background of the toolbar.
	DrawContext.DrawBox(0.0f, 0.0f, ViewWidth, Viewport.GetPosY(), WhiteBrush, BackgroundColor);

	// Fill the background of the vertical scrollbar.
	{
		const float ScrollBarHeight = Viewport.GetScrollableAreaHeight();
		if (ScrollBarHeight > 0)
		{
			constexpr float ScrollBarWidth = 12.0f;
			const     float ScrollBarPosX = ViewWidth - ScrollBarWidth;
			const     float ScrollBarPosY = Viewport.GetPosY() + Viewport.GetTopOffset();
			DrawContext.DrawBox(ScrollBarPosX, ScrollBarPosY, ScrollBarWidth, ScrollBarHeight, WhiteBrush, BackgroundColor);
		}
	}
	// Fill the background of the horizontal scrollbar.
	{
		const     float ScrollBarWidth = ViewWidth;
		constexpr float ScrollBarHeight = 12.0f;
		constexpr float ScrollBarPosX = 0.0f;
		const     float ScrollBarPosY = ViewHeight - ScrollBarHeight;
		DrawContext.DrawBox(ScrollBarPosX, ScrollBarPosY, ScrollBarWidth, ScrollBarHeight, WhiteBrush, BackgroundColor);
	}

	//////////////////////////////////////////////////
	// Draw the overscroll indication lines.

	constexpr float OverscrollLineSize = 1.0f;
	constexpr int32 OverscrollLineCount = 8;

	if (OverscrollLeft > 0.0f)
	{
		// TODO: single box with gradient opacity
		const float OverscrollLineY = Viewport.GetPosY();
		const float OverscrollLineH = Viewport.GetHeight();
		for (int32 LineIndex = 0; LineIndex < OverscrollLineCount; ++LineIndex)
		{
			const float Opacity = OverscrollLeft * static_cast<float>(OverscrollLineCount - LineIndex) / static_cast<float>(OverscrollLineCount);
			DrawContext.DrawBox(static_cast<float>(LineIndex) * OverscrollLineSize, OverscrollLineY, OverscrollLineSize, OverscrollLineH, WhiteBrush, FLinearColor(1.0f, 0.1f, 0.1f, Opacity));
		}
	}
	if (OverscrollRight > 0.0f)
	{
		const float OverscrollLineY = Viewport.GetPosY();
		const float OverscrollLineH = Viewport.GetHeight();
		for (int32 LineIndex = 0; LineIndex < OverscrollLineCount; ++LineIndex)
		{
			const float Opacity = OverscrollRight * static_cast<float>(OverscrollLineCount - LineIndex) / static_cast<float>(OverscrollLineCount);
			DrawContext.DrawBox(ViewWidth - static_cast<float>(1 + LineIndex) * OverscrollLineSize, OverscrollLineY, OverscrollLineSize, OverscrollLineH, WhiteBrush, FLinearColor(1.0f, 0.1f, 0.1f, Opacity));
		}
	}
	if (OverscrollTop > 0.0f)
	{
		const float OverscrollLineY = Viewport.GetPosY() + Viewport.GetTopOffset();
		for (int32 LineIndex = 0; LineIndex < OverscrollLineCount; ++LineIndex)
		{
			const float Opacity = OverscrollTop * static_cast<float>(OverscrollLineCount - LineIndex) / static_cast<float>(OverscrollLineCount);
			DrawContext.DrawBox(0.0f, OverscrollLineY + static_cast<float>(LineIndex) * OverscrollLineSize, ViewWidth, OverscrollLineSize, WhiteBrush, FLinearColor(1.0f, 0.1f, 0.1f, Opacity));
		}
	}
	if (OverscrollBottom > 0.0f)
	{
		const float OverscrollLineY = Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset();
		for (int32 LineIndex = 0; LineIndex < OverscrollLineCount; ++LineIndex)
		{
			const float Opacity = OverscrollBottom * static_cast<float>(OverscrollLineCount - LineIndex) / static_cast<float>(OverscrollLineCount);
			DrawContext.DrawBox(0.0f, OverscrollLineY - static_cast<float>(1 + LineIndex) * OverscrollLineSize, ViewWidth, OverscrollLineSize, WhiteBrush, FLinearColor(1.0f, 0.1f, 0.1f, Opacity));
		}
	}

	//////////////////////////////////////////////////

	const bool bShouldDisplayDebugInfo = IsDebugInfoEnabled();
	if (bShouldDisplayDebugInfo)
	{
		const FSlateFontInfo& SummaryFont = MainFont;

		const float MaxFontCharHeight = static_cast<float>(FontMeasureService->Measure(TEXT("!"), SummaryFont, FontScale).Y / FontScale);
		const float DbgDY = MaxFontCharHeight;

		const float DbgW = 320.0f;
		const float DbgH = DbgDY * static_cast<float>(8 + GetExtraDebugInfoLineCount()) + 3.0f;
		const float DbgX = ViewWidth - DbgW - 20.0f;
		float DbgY = Viewport.GetPosY() + Viewport.GetTopOffset() + 10.0f;

		DrawContext.LayerId++;

		DrawContext.DrawBox(DbgX - 2.0f, DbgY - 2.0f, DbgW, DbgH, WhiteBrush, FLinearColor(1.0f, 1.0f, 1.0f, 0.9f));
		DrawContext.LayerId++;

		FLinearColor DbgTextColor(0.0f, 0.0f, 0.0f, 0.9f);

		//////////////////////////////////////////////////
		// Display the "Draw" performance info.

		// Time interval since last OnPaint call.
		const uint64 CurrentTime = FPlatformTime::Cycles64();
		const uint64 OnPaintDeltaTime = CurrentTime - LastOnPaintTime;
		LastOnPaintTime = CurrentTime;
		OnPaintDeltaTimeHistory.AddValue(OnPaintDeltaTime); // saved for last 32 OnPaint calls
		const uint64 AvgOnPaintDeltaTime = OnPaintDeltaTimeHistory.ComputeAverage();
		const uint64 AvgOnPaintDeltaTimeMs = FStopwatch::Cycles64ToMilliseconds(AvgOnPaintDeltaTime);
		const double AvgOnPaintFps = AvgOnPaintDeltaTimeMs != 0 ? 1.0 / FStopwatch::Cycles64ToSeconds(AvgOnPaintDeltaTime) : 0.0;

		const uint64 AvgPreDrawTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(PreDrawTracksDurationHistory.ComputeAverage());
		const uint64 AvgDrawTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(DrawTracksDurationHistory.ComputeAverage());
		const uint64 AvgPostDrawTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(PostDrawTracksDurationHistory.ComputeAverage());
		const uint64 AvgTotalDrawDurationMs = FStopwatch::Cycles64ToMilliseconds(TotalDrawDurationHistory.ComputeAverage());

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Printf(TEXT("D: %" UINT64_FMT " ms + %" UINT64_FMT " ms + %" UINT64_FMT " ms + %" UINT64_FMT " ms = %" UINT64_FMT " ms | + %" UINT64_FMT " ms = %" UINT64_FMT " ms (%" INT64_FMT " fps)"),
				AvgPreDrawTracksDurationMs, // pre-draw tracks time
				AvgDrawTracksDurationMs, // draw tracks time
				AvgPostDrawTracksDurationMs, // post-draw tracks time
				AvgTotalDrawDurationMs - AvgPreDrawTracksDurationMs - AvgDrawTracksDurationMs - AvgPostDrawTracksDurationMs, // other draw code
				AvgTotalDrawDurationMs,
				AvgOnPaintDeltaTimeMs - AvgTotalDrawDurationMs, // other overhead to OnPaint calls
				AvgOnPaintDeltaTimeMs, // average time between two OnPaint calls
				FMath::RoundToInt(AvgOnPaintFps)), // framerate of OnPaint calls
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display the "update" performance info.

		const uint64 AvgPreUpdateTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(PreUpdateTracksDurationHistory.ComputeAverage());
		const uint64 AvgUpdateTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(UpdateTracksDurationHistory.ComputeAverage());
		const uint64 AvgPostUpdateTracksDurationMs = FStopwatch::Cycles64ToMilliseconds(PostUpdateTracksDurationHistory.ComputeAverage());
		const uint64 AvgTickDurationMs = FStopwatch::Cycles64ToMilliseconds(TickDurationHistory.ComputeAverage());

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Printf(TEXT("U avg: %llu ms + %llu ms + %llu ms + %llu ms = %llu ms"),
				AvgPreUpdateTracksDurationMs,
				AvgUpdateTracksDurationMs,
				AvgPostUpdateTracksDurationMs,
				AvgTickDurationMs - AvgPreUpdateTracksDurationMs - AvgUpdateTracksDurationMs - AvgPostUpdateTracksDurationMs,
				AvgTickDurationMs),
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display timing events stats.

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Format(TEXT("{0} events : {1} ({2}) boxes, {3} borders, {4} texts"),
			{
				FText::AsNumber(Helper.GetNumEvents()).ToString(),
				FText::AsNumber(Helper.GetNumDrawBoxes()).ToString(),
				FText::AsPercent((double)Helper.GetNumDrawBoxes() / (Helper.GetNumDrawBoxes() + Helper.GetNumMergedBoxes())).ToString(),
				FText::AsNumber(Helper.GetNumDrawBorders()).ToString(),
				FText::AsNumber(Helper.GetNumDrawTexts()).ToString(),
				//OutDrawElements.GetRootDrawLayer().GetElementCount(),
			}),
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display extra debug info.

		TArray<FString> ExtraLines;
		GetExtraDebugInfoLines(ExtraLines);
		for (const FString& Line : ExtraLines)
		{
			DrawContext.DrawText(DbgX, DbgY, Line, SummaryFont, DbgTextColor);
			DbgY += DbgDY;
		}

		//////////////////////////////////////////////////
		// Display Graph track stats.

		if (GraphTrack)
		{
			DrawContext.DrawText
			(
				DbgX, DbgY,
				FString::Format(TEXT("{0} events : {1} points, {2} lines, {3} boxes"),
					{
						FText::AsNumber(GraphTrack->GetNumAddedEvents()).ToString(),
						FText::AsNumber(GraphTrack->GetNumDrawPoints()).ToString(),
						FText::AsNumber(GraphTrack->GetNumDrawLines()).ToString(),
						FText::AsNumber(GraphTrack->GetNumDrawBoxes()).ToString(),
					}),
					SummaryFont, DbgTextColor
			);
			DbgY += DbgDY;
		}

		//////////////////////////////////////////////////
		// Display viewport's horizontal info (scale).

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Printf(TEXT("SX: %g (100px = %s)"),
				Viewport.GetScaleX(),
				*FormatTimeAuto(100.0 / Viewport.GetScaleX())), // duration for 100px
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display viewport's horizontal info (time).

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Printf(TEXT("Time: %gs + %gs = %gs,  Max: %s"),
				Viewport.GetStartTime(),
				Viewport.GetEndTime() - Viewport.GetStartTime(),
				Viewport.GetEndTime(),
				*FormatTimeAuto(Viewport.GetMaxValidTime())),
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display viewport's vertical info.

		DrawContext.DrawText
		(
			DbgX, DbgY,
			FString::Printf(TEXT("Y: %.2f,  H: %g,  VH: %g"),
				Viewport.GetScrollPosY(),
				Viewport.GetScrollHeight(),
				Viewport.GetHeight()),
			SummaryFont, DbgTextColor
		);
		DbgY += DbgDY;

		//////////////////////////////////////////////////
		// Display input related debug info.

		FString InputStr = FString::Printf(TEXT("(%.0f, %.0f)"), MousePosition.X, MousePosition.Y);
		if (bIsSpaceBarKeyPressed) InputStr += " Space";
		if (bIsLMB_Pressed) InputStr += " LMB";
		if (bIsRMB_Pressed) InputStr += " RMB";
		if (bIsPanning) InputStr += " Panning";
		if (bIsSelecting) InputStr += " Selecting";
		if (bIsDragging) InputStr += " Dragging";
		if (bIsAutoZooming) InputStr += " Zooming";
		if (TimeRulerTrack->IsScrubbing()) InputStr += " Scrubbing";
		DrawContext.DrawText(DbgX, DbgY, InputStr, SummaryFont, DbgTextColor);
		DbgY += DbgDY;
	}

	//////////////////////////////////////////////////

	Stopwatch.Stop();
	TotalDrawDurationHistory.AddValue(Stopwatch.AccumulatedTime);

	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, LayerId, InWidgetStyle, bParentEnabled && IsEnabled());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TCHAR* SBaseTimingView::GetLocationName(ETimingTrackLocation Location)
{
	switch (Location)
	{
	case ETimingTrackLocation::TopDocked:		return TEXT("Top Docked");
	case ETimingTrackLocation::BottomDocked:	return TEXT("Bottom Docked");
	case ETimingTrackLocation::Scrollable:		return TEXT("Scrollable");
	case ETimingTrackLocation::Foreground:		return TEXT("Foreground");
	default:									return nullptr;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::AddTrack(TSharedPtr<FBaseTimingTrack> Track, ETimingTrackLocation Location)
{
	check(Track.IsValid());

	check(Location == ETimingTrackLocation::Scrollable ||
		  Location == ETimingTrackLocation::TopDocked ||
		  Location == ETimingTrackLocation::BottomDocked ||
		  Location == ETimingTrackLocation::Foreground);

	const TCHAR* LocationName = GetLocationName(Location);
	TArray<TSharedPtr<FBaseTimingTrack>>& TrackList = const_cast<TArray<TSharedPtr<FBaseTimingTrack>>&>(GetTrackList(Location));

	const int32 MaxNumTracks = 1000;
	if (TrackList.Num() >= MaxNumTracks)
	{
		UE_LOGF(LogInsights, Warning, "Too many tracks already created (%d tracks)! Ignoring %ls track : %ls (\"%ls\")",
			TrackList.Num(),
			LocationName,
			*Track->GetTypeName().ToString(),
			*Track->GetName());
		return;
	}

	ensure(Track->GetLocation() == ETimingTrackLocation::None);
	Track->SetLocation(Location);

	check(!AllTracks.Contains(Track->GetId()));
	AllTracks.Add(Track->GetId(), Track);

	TrackList.Add(Track);
	Algo::SortBy(TrackList, &FBaseTimingTrack::GetOrder);

	if (Location == ETimingTrackLocation::Scrollable)
	{
		InvalidateScrollableTracksOrder();
	}

	OnTrackAddedDelegate.Broadcast(Track);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::RemoveTrack(TSharedPtr<FBaseTimingTrack> Track)
{
	check(Track.IsValid());

	if (AllTracks.Remove(Track->GetId()) > 0)
	{
		const ETimingTrackLocation Location = Track->GetLocation();
		check(Location == ETimingTrackLocation::Scrollable ||
			  Location == ETimingTrackLocation::TopDocked ||
			  Location == ETimingTrackLocation::BottomDocked ||
			  Location == ETimingTrackLocation::Foreground);

		Track->SetLocation(ETimingTrackLocation::None);

		TArray<TSharedPtr<FBaseTimingTrack>>& TrackList = const_cast<TArray<TSharedPtr<FBaseTimingTrack>>&>(GetTrackList(Location));

		TrackList.Remove(Track);

		if (Location == ETimingTrackLocation::Scrollable)
		{
			InvalidateScrollableTracksOrder();
		}

		OnTrackRemovedDelegate.Broadcast(Track);

		return true;
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::InvalidateScrollableTracksOrder()
{
	bScrollableTracksOrderIsDirty = true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateScrollableTracksOrder()
{
	if (bScrollableTracksOrderIsDirty)
	{
		Algo::SortBy(ScrollableTracks, &FBaseTimingTrack::GetOrder);
		bScrollableTracksOrderIsDirty = false;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::AllowTracksToProcessOnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDown(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDown(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDown(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDown(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	return FReply::Unhandled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply Reply = AllowTracksToProcessOnMouseButtonDown(MyGeometry, MouseEvent);
	if (Reply.IsEventHandled())
	{
		return Reply;
	}

	MousePositionOnButtonDown = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	MousePosition = MousePositionOnButtonDown;

	// If a zoom animation is in progress, cancel it (snaps to the desired target position and scale).
	CancelAutoZooming();

	if (bAllowPanningOnScreenEdges)
	{
		const FVector2f ScreenSpacePosition = FVector2f(MouseEvent.GetScreenSpacePosition());
		DPIScaleFactor = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(ScreenSpacePosition.X, ScreenSpacePosition.Y);

		EdgeFrameCountX = 0;
		EdgeFrameCountY = 0;
	}

	bool bStartPanningSelectingOrScrubbing = false;
	bool bStartPanning = false;
	bool bStartSelecting = false;
	bool bStartScrubbing = false;

	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (!bIsRMB_Pressed)
		{
			bIsLMB_Pressed = true;
			bStartPanningSelectingOrScrubbing = true;
			SelectHoveredTimingTrack();
		}
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (!bIsLMB_Pressed)
		{
			bIsRMB_Pressed = true;
			bStartPanningSelectingOrScrubbing = true;
			SelectHoveredTimingTrack();
		}
	}

	TSharedPtr<FTimeMarker> ScrubbingTimeMarker = nullptr;

	if (bStartPanningSelectingOrScrubbing)
	{
		bool bIsHoveringTimeRulerTrack = false;
		if (TimeRulerTrack->IsVisible())
		{
			bIsHoveringTimeRulerTrack = MousePositionOnButtonDown.Y >= TimeRulerTrack->GetPosY() &&
										MousePositionOnButtonDown.Y < TimeRulerTrack->GetPosY() + TimeRulerTrack->GetHeight();
			if (bIsHoveringTimeRulerTrack)
			{
				if (MouseEvent.GetModifierKeys().IsControlDown())
				{
					ScrubbingTimeMarker = DefaultTimeMarker;
				}
				else
				{
					ScrubbingTimeMarker = TimeRulerTrack->GetTimeMarkerAtPos(MousePositionOnButtonDown, Viewport);
				}
			}
		}

		if (bIsSpaceBarKeyPressed)
		{
			bStartPanning = true;
		}
		else if (ScrubbingTimeMarker)
		{
			bStartScrubbing = true;
		}
		else if (bIsHoveringTimeRulerTrack || (MouseEvent.GetModifierKeys().IsControlDown() && MouseEvent.GetModifierKeys().IsShiftDown()))
		{
			bStartSelecting = true;
		}
		else
		{
			bStartPanning = true;
		}

		// Capture mouse, so we can drag outside this widget.
		if (bAllowPanningOnScreenEdges)
		{
			Reply = FReply::Handled().CaptureMouse(SharedThis(this)).UseHighPrecisionMouseMovement(SharedThis(this)).SetUserFocus(SharedThis(this), EFocusCause::Mouse);
		}
		else
		{
			Reply = FReply::Handled().CaptureMouse(SharedThis(this));
		}
	}

	if (bPreventThrottling)
	{
		Reply.PreventThrottling();
	}

	if (bStartScrubbing)
	{
		bIsPanning = false;
		bIsDragging = false;
		TimeRulerTrack->StartScrubbing(ScrubbingTimeMarker.ToSharedRef());
	}
	else if (bStartPanning)
	{
		bIsPanning = true;
		bIsDragging = false;
		TimeRulerTrack->StopScrubbing();

		ViewportStartTimeOnButtonDown = Viewport.GetStartTime();
		ViewportScrollPosYOnButtonDown = Viewport.GetScrollPosY();

		if (MouseEvent.GetModifierKeys().IsControlDown())
		{
			// Allow panning only horizontally.
			PanningMode = EPanningMode::Horizontal;
		}
		else if (MouseEvent.GetModifierKeys().IsShiftDown())
		{
			// Allow panning only vertically.
			PanningMode = EPanningMode::Vertical;
		}
		else
		{
			// Allow panning both horizontally and vertically.
			PanningMode = EPanningMode::HorizontalAndVertical;
		}
	}
	else if (bStartSelecting)
	{
		bIsSelecting = true;
		bIsDragging = false;
		TimeRulerTrack->StopScrubbing();

		SelectionStartTime = Viewport.SlateUnitsToTime(static_cast<float>(MousePositionOnButtonDown.X));
		SelectionEndTime = SelectionStartTime;
		LastSelectionType = ESelectionType::None;
		RaiseSelectionChanging();
	}

	return Reply;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::AllowTracksToProcessOnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonUp(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonUp(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonUp(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonUp(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	return FReply::Unhandled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply Reply = AllowTracksToProcessOnMouseButtonUp(MyGeometry, MouseEvent);
	if (Reply.IsEventHandled())
	{
		return Reply;
	}

	MousePositionOnButtonUp = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	MousePosition = MousePositionOnButtonUp;

	bool bIsMouseClick = MousePositionOnButtonUp.Equals(MousePositionOnButtonDown, 2.0f);

	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (bIsLMB_Pressed)
		{
			if (bIsPanning)
			{
				PanningMode = EPanningMode::None;
				bIsPanning = false;
			}
			else if (bIsSelecting)
			{
				SelectTimeInterval(SelectionStartTime, SelectionEndTime - SelectionStartTime);
				bIsSelecting = false;
				bIsMouseClick = false;
			}
			else if (TimeRulerTrack->IsScrubbing())
			{
				RaiseTimeMarkerChanged(TimeRulerTrack->GetScrubbingTimeMarker());
				TimeRulerTrack->StopScrubbing();
				bIsMouseClick = false;
			}

			if (bIsMouseClick)
			{
				UpdateHoveredTimingEvent(static_cast<float>(MousePositionOnButtonUp.X), static_cast<float>(MousePositionOnButtonUp.Y));

				if (MouseEvent.GetModifierKeys().IsControlDown())
				{
					if (SelectedEvent.IsValid() && HoveredEvent.IsValid())
					{
						// Select the time region that includes both the current selected event and the new event to be selected.
						const double RegionStartTime = FMath::Min(SelectedEvent->GetStartTime(), HoveredEvent->GetStartTime());
						const double RegionEndTime = FMath::Max(Viewport.RestrictEndTime(SelectedEvent->GetEndTime()), Viewport.RestrictEndTime(HoveredEvent->GetEndTime()));
						SelectTimeInterval(RegionStartTime, RegionEndTime - RegionStartTime);
					}
				}

				// Select the hovered timing event (if any).
				SelectHoveredTimingTrack();
				SelectHoveredTimingEvent();

				OnTimingEventClicked(HoveredEvent, MouseEvent);

				// When clicking on an empty space...
				if (!SelectedEvent.IsValid())
				{
					// ...reset selection.
					SelectionEndTime = SelectionStartTime = 0.0;
					LastSelectionType = ESelectionType::None;
					RaiseSelectionChanged();
				}
			}

			bIsDragging = false;

			// Release mouse as we no longer drag.
			Reply = FReply::Handled().ReleaseMouseCapture();

			bIsLMB_Pressed = false;
		}
	}
	else if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		if (bIsRMB_Pressed)
		{
			if (bIsPanning)
			{
				PanningMode = EPanningMode::None;
				bIsPanning = false;
			}
			else if (bIsSelecting)
			{
				RaiseSelectionChanged();
				bIsSelecting = false;
			}
			else if (TimeRulerTrack->IsScrubbing())
			{
				RaiseTimeMarkerChanged(TimeRulerTrack->GetScrubbingTimeMarker());
				TimeRulerTrack->StopScrubbing();
				bIsMouseClick = false;
			}

			if (bIsMouseClick)
			{
				SelectHoveredTimingTrack();
				ShowContextMenu(MouseEvent);
			}

			bIsDragging = false;

			// Release mouse as we no longer drag.
			Reply = FReply::Handled().ReleaseMouseCapture();

			bIsRMB_Pressed = false;
		}
	}

	return Reply;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::AllowTracksToProcessOnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDoubleClick(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDoubleClick(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDoubleClick(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (TrackPtr->IsVisible())
		{
			FReply Reply = TrackPtr->OnMouseButtonDoubleClick(MyGeometry, MouseEvent);
			if (Reply.IsEventHandled())
			{
				return Reply;
			}
		}
	}

	return FReply::Unhandled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnMouseButtonDoubleClick(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply Reply = AllowTracksToProcessOnMouseButtonDoubleClick(MyGeometry, MouseEvent);
	if (Reply.IsEventHandled())
	{
		return Reply;
	}

	if (MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (HoveredEvent.IsValid())
		{
			if (MouseEvent.GetModifierKeys().IsControlDown())
			{
				const double EndTime = Viewport.RestrictEndTime(HoveredEvent->GetEndTime());
				SelectTimeInterval(HoveredEvent->GetStartTime(), EndTime - HoveredEvent->GetStartTime());
			}
			else
			{
				if (HoveredEvent->Is<FTimingEvent>() &&
					IsFilterByEventType(HoveredEvent->As<FTimingEvent>().GetType()))
				{
					SetEventFilter(nullptr); // reset filter
				}
				else
				{
					SetEventFilter(HoveredEvent->GetTrack()->GetFilterByEvent(HoveredEvent));
				}
			}
		}
		else
		{
			if (TimingEventFilter.IsValid())
			{
				TimingEventFilter.Reset();
				Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::HInvalidated);
			}
		}

		Reply = FReply::Handled();
	}

	return Reply;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	FReply Reply = FReply::Unhandled();

	MousePosition = FVector2D(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));

	const FVector2f CursorDelta = MouseEvent.GetCursorDelta();

	if (bIsPanning && bAllowPanningOnScreenEdges)
	{
		if (MouseEvent.GetScreenSpacePosition().X == MouseEvent.GetLastScreenSpacePosition().X)
		{
			++EdgeFrameCountX;
		}
		else
		{
			EdgeFrameCountX = 0;
		}

		if (EdgeFrameCountX > 10) // handle delay between high precision mouse movement and update of the actual cursor position
		{
			MousePositionOnButtonDown.X -= CursorDelta.X / DPIScaleFactor;
		}

		if (MouseEvent.GetScreenSpacePosition().Y == MouseEvent.GetLastScreenSpacePosition().Y)
		{
			++EdgeFrameCountY;
		}
		else
		{
			EdgeFrameCountY = 0;
		}

		if (EdgeFrameCountY > 10) // handle delay between high precision mouse movement and update of the actual cursor position
		{
			MousePositionOnButtonDown.Y -= CursorDelta.Y / DPIScaleFactor;
		}
	}

	if (!CursorDelta.IsZero())
	{
		if (bIsPanning)
		{
			if (HasMouseCapture())
			{
				bIsDragging = true;

				if ((int32)PanningMode & (int32)EPanningMode::Horizontal)
				{
					const double StartTime = ViewportStartTimeOnButtonDown + static_cast<double>(MousePositionOnButtonDown.X - MousePosition.X) / Viewport.GetScaleX();
					ScrollAtTime(StartTime);
				}

				if ((int32)PanningMode & (int32)EPanningMode::Vertical)
				{
					const float ScrollPosY = ViewportScrollPosYOnButtonDown + static_cast<float>(MousePositionOnButtonDown.Y - MousePosition.Y);
					ScrollAtPosY(ScrollPosY);
				}
			}
		}
		else if (bIsSelecting)
		{
			if (HasMouseCapture())
			{
				bIsDragging = true;

				SelectionStartTime = Viewport.SlateUnitsToTime(static_cast<float>(MousePositionOnButtonDown.X));
				SelectionEndTime = Viewport.SlateUnitsToTime(static_cast<float>(MousePosition.X));
				if (SelectionStartTime > SelectionEndTime)
				{
					double Temp = SelectionStartTime;
					SelectionStartTime = SelectionEndTime;
					SelectionEndTime = Temp;
				}
				LastSelectionType = ESelectionType::TimeRange;
				RaiseSelectionChanging();
			}
		}
		else if (TimeRulerTrack->IsScrubbing())
		{
			if (HasMouseCapture())
			{
				bIsDragging = true;
				double Time = Viewport.SlateUnitsToTime(static_cast<float>(MousePosition.X));

				Time = SnapScrubbingTime(Time, Viewport.GetScaleX());

				TSharedRef<FTimeMarker> ScrubbingTimeMarker = TimeRulerTrack->GetScrubbingTimeMarker();
				ScrubbingTimeMarker->SetTime(Time);
				RaiseTimeMarkerChanging(ScrubbingTimeMarker);
			}
		}
		else
		{
			UpdateHoveredTimingEvent(static_cast<float>(MousePosition.X), static_cast<float>(MousePosition.Y));
		}

		Reply = FReply::Handled();
	}

	return Reply;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::OnMouseEnter(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	if (!HasMouseCapture())
	{
		// No longer dragging (unless we have mouse capture).
		bIsDragging = false;
		bIsPanning = false;
		bIsSelecting = false;

		bIsLMB_Pressed = false;
		bIsRMB_Pressed = false;

		MousePosition = FVector2D::ZeroVector;

		if (HoveredTrack.IsValid())
		{
			HoveredTrack.Reset();
			OnHoveredTrackChangedDelegate.Broadcast(HoveredTrack);
		}
		if (HoveredEvent.IsValid())
		{
			HoveredEvent.Reset();
			OnHoveredEventChangedDelegate.Broadcast(HoveredEvent);
		}
		Tooltip.SetDesiredOpacity(0.0f);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetModifierKeys().IsShiftDown())
	{
		if (GraphTrack.IsValid() &&
			GraphTrack->IsVisible() &&
			MousePosition.Y >= GraphTrack->GetPosY() &&
			MousePosition.Y < GraphTrack->GetPosY() + GraphTrack->GetHeight())
		{
			// Zoom in/out vertically.
			const double Delta = MouseEvent.GetWheelDelta();
			constexpr double ZoomStep = 0.25; // as percent
			constexpr double MinScaleY = 0.0001;
			constexpr double MaxScaleY = 1.0e10;
			double ScaleY = GraphTrack->GetSharedValueViewport().GetScaleY();
			if (Delta > 0)
			{
				ScaleY *= FMath::Pow(1.0 + ZoomStep, Delta);
				if (ScaleY > MaxScaleY)
				{
					ScaleY = MaxScaleY;
				}
			}
			else
			{
				ScaleY *= FMath::Pow(1.0 / (1.0 + ZoomStep), -Delta);
				if (ScaleY < MinScaleY)
				{
					ScaleY = MinScaleY;
				}
			}
			GraphTrack->GetSharedValueViewport().SetScaleY(ScaleY);

			for (const TSharedPtr<FGraphSeries>& Series : GraphTrack->GetSeries())
			{
				if (Series->IsUsingSharedViewport())
				{
					Series->SetScaleY(ScaleY);
					Series->SetDirtyFlag();
				}
			}
		}
		else
		{
			// Scroll vertically.
			constexpr float ScrollSpeedY = 16.0f * 3;
			const float NewScrollPosY = Viewport.GetScrollPosY() - ScrollSpeedY * MouseEvent.GetWheelDelta();
			ScrollAtPosY(EnforceVerticalScrollLimits(NewScrollPosY));
		}
	}
	else if (MouseEvent.GetModifierKeys().IsControlDown())
	{
		if (HoveredTrack.IsValid())
		{
			SelectHoveredTimingTrack();
		}

		// Scroll horizontally.
		CancelAutoZooming();
		const double ScrollSpeedX = Viewport.GetDurationForViewportDX(16.0 * 3);
		const double NewStartTime = Viewport.GetStartTime() - ScrollSpeedX * MouseEvent.GetWheelDelta();
		ScrollAtTime(EnforceHorizontalScrollLimits(NewStartTime));
	}
	else
	{
		if (HoveredTrack.IsValid())
		{
			SelectHoveredTimingTrack();
		}

		// Zoom in/out horizontally.
		const float Delta = MouseEvent.GetWheelDelta();
		if (bAutoScroll)
		{
			// While auto-scrolling, zooming only changes the scale X; it should not change the X position.
			const double NewScaleX = Viewport.ComputeRelativeZoomScaleX(Viewport.GetScaleX(), Delta);
			if (Viewport.SetScaleX(NewScaleX))
			{
				ApplyAutoScroll();
				UpdateHorizontalScrollBar();
			}
		}
		else if (bIsSmoothZoomingEnabled && !bIsDragging && !bIsPanning && !bIsSelecting)
		{
			const double CurrentScaleX = bIsAutoZooming ? ZoomTargetScaleX : Viewport.GetScaleX();
			double NewScaleX = FTimingTrackViewport::ComputeRelativeZoomScaleX(CurrentScaleX, Delta);
			NewScaleX = FMath::Clamp(NewScaleX, Viewport.GetMinScaleX(), Viewport.GetMaxScaleX());
			if (NewScaleX != Viewport.GetScaleX())
			{
				bIsAutoZooming = true;
				ZoomOriginScaleX = Viewport.GetScaleX();
				ZoomTargetScaleX = NewScaleX;
				ZoomFixedX = static_cast<float>(MousePosition.X);
				UpdateAutoZooming(1.0 / 60.0);
			}
		}
		else
		{
			CancelAutoZooming();
			if (Viewport.RelativeZoomWithFixedX(Delta, static_cast<float>(MousePosition.X)))
			{
				UpdateHorizontalScrollBar();
			}
		}
	}

	return FReply::Handled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FCursorReply SBaseTimingView::OnCursorQuery(const FGeometry& MyGeometry, const FPointerEvent& CursorEvent) const
{
	if (bIsPanning)
	{
		if (bIsDragging)
		{
			return FCursorReply::Cursor(EMouseCursor::GrabHand);
		}
	}
	else if (bIsSelecting)
	{
		if (bIsDragging)
		{
			return FCursorReply::Cursor(EMouseCursor::ResizeLeftRight);
		}
	}
	else if (bIsSpaceBarKeyPressed)
	{
		return FCursorReply::Cursor(EMouseCursor::GrabHand);
	}

	return FCursorReply::Unhandled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::F)
	{
		if (!InKeyEvent.GetModifierKeys().IsControlDown() && !InKeyEvent.GetModifierKeys().IsShiftDown())
		{
			FrameSelection();
			return FReply::Handled();
		}
	}
	else if (InKeyEvent.GetKey() == EKeys::C)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			if (SelectedEvent.IsValid())
			{
				SelectedEvent->GetTrack()->OnClipboardCopyEvent(*SelectedEvent);
			}
			return FReply::Handled();
		}
	}
	else if (InKeyEvent.GetKey() == EKeys::Equals ||
			 InKeyEvent.GetKey() == EKeys::Add)
	{
		// Zoom In
		CancelAutoZooming();
		const double ScaleX = Viewport.GetScaleX() * 1.25;
		if (Viewport.ZoomWithFixedX(ScaleX, Viewport.GetWidth() / 2))
		{
			UpdateHorizontalScrollBar();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Hyphen ||
			 InKeyEvent.GetKey() == EKeys::Subtract)
	{
		// Zoom Out
		CancelAutoZooming();
		const double ScaleX = Viewport.GetScaleX() / 1.25;
		if (Viewport.ZoomWithFixedX(ScaleX, Viewport.GetWidth() / 2))
		{
			UpdateHorizontalScrollBar();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Left)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			// Scroll Left
			CancelAutoZooming();
			const double NewStartTime = Viewport.GetStartTime() - Viewport.GetDuration() * 0.05;
			ScrollAtTime(EnforceHorizontalScrollLimits(NewStartTime));
		}
		else
		{
			SelectLeftTimingEvent();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Right)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			// Scroll Right
			CancelAutoZooming();
			const double NewStartTime = Viewport.GetStartTime() + Viewport.GetDuration() * 0.05;
			ScrollAtTime(EnforceHorizontalScrollLimits(NewStartTime));
		}
		else
		{
			SelectRightTimingEvent();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Up)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			// Scroll Up
			const float NewScrollPosY = Viewport.GetScrollPosY() - 16.0f * 3;
			ScrollAtPosY(EnforceVerticalScrollLimits(NewScrollPosY));
		}
		else
		{
			SelectUpTimingEvent();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Down)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			// Scroll Down
			const float NewScrollPosY = Viewport.GetScrollPosY() + 16.0f * 3;
			ScrollAtPosY(EnforceVerticalScrollLimits(NewScrollPosY));
		}
		else
		{
			SelectDownTimingEvent();
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::Enter)
	{
		// Enter: Selects the time range of the currently selected timing event.
		if (SelectedEvent.IsValid())
		{
			const double Duration = Viewport.RestrictDuration(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			SelectTimeInterval(SelectedEvent->GetStartTime(), Duration);
		}
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::SpaceBar)
	{
		bIsSpaceBarKeyPressed = true;
		FSlateApplication::Get().QueryCursor();
		return FReply::Handled();
	}
	else if (InKeyEvent.GetKey() == EKeys::D)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown() && InKeyEvent.GetModifierKeys().IsShiftDown())
		{
			// Ctrl+Shift+D: Toggles down-sampling on/off (for debugging purposes only).
			FTimingEventsTrack::bUseDownSampling = !FTimingEventsTrack::bUseDownSampling;
			Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::HInvalidated);
			return FReply::Handled();
		}
	}
	else if (InKeyEvent.GetKey() == EKeys::A)
	{
		if (InKeyEvent.GetModifierKeys().IsControlDown())
		{
			// Ctrl+A: Selects the entire time range of session.
			SelectTimeInterval(0, Viewport.GetMaxValidTime());
			return FReply::Handled();
		}
	}

	if (CommandList->ProcessCommandBindings(InKeyEvent))
	{
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FReply SBaseTimingView::OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::SpaceBar)
	{
		bIsSpaceBarKeyPressed = false;
		FSlateApplication::Get().QueryCursor();
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyUp(MyGeometry, InKeyEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ShowContextMenu(const FPointerEvent& MouseEvent)
{
	const FBaseTimingViewCommands& BaseCommands = FBaseTimingViewCommands::Get();

	TSharedRef<FExtender> MenuExtender = MakeShared<FExtender>();
	for (const TSharedRef<ITimingViewFeature>& Feature : Features)
	{
		Feature->ExtendContextMenu(SharedThis(this), MenuExtender);
	}
	ExtendContextMenu(MenuExtender);

	const bool bShouldCloseWindowAfterMenuSelection = true;
	FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, CommandList, MenuExtender);

	bool bHasAnyActions = false;

	if (HoveredTrack.IsValid())
	{
		MenuBuilder.BeginSection(TEXT("Track"), FText::FromString(HoveredTrack->GetName()));
		CreateTrackLocationMenu(MenuBuilder, HoveredTrack.ToSharedRef());
		MenuBuilder.EndSection();

		HoveredTrack->BuildContextMenu(MenuBuilder);
		MenuBuilder.AddSeparator();
		bHasAnyActions = true;
	}

	MenuBuilder.BeginSection(TEXT("TimingViewMisc"));
	{
		MenuBuilder.AddMenuEntry(BaseCommands.QuickFind,
			FName("QuickFind"),
			TAttribute<FText>(),
			TAttribute<FText>(),
			FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.Find"));

		if (HoveredEvent)
		{
			double RangeStart = HoveredEvent->GetStartTime();
			double RangeDuration = Viewport.RestrictEndTime(HoveredEvent->GetEndTime()) - RangeStart;

			MenuBuilder.AddMenuEntry(
				LOCTEXT("ContextMenu_SelectEventTimeRange", "Select Time Range of Event"),
				FText(),
				FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.SelectEventRange"),
				FUIAction(FExecuteAction::CreateLambda([this, RangeStart, RangeDuration]()
					{
						SelectTimeInterval(RangeStart, RangeDuration);
					})),
				NAME_None,
				EUserInterfaceActionType::Button
			);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("ContextMenu_Copy", "Copy Event To Clipboard"),
				FText(),
				FSlateIcon(FAppStyle::Get().GetStyleSetName(), "GenericCommands.Copy"),
				FUIAction(FExecuteAction::CreateLambda([Event=HoveredEvent]()
					{
						Event->GetTrack()->OnClipboardCopyEvent(*Event);
					})),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}

		bHasAnyActions = true;
	}
	MenuBuilder.EndSection();

	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			bHasAnyActions |= Extender->ExtendGlobalContextMenu(*this, MenuBuilder);
		}
	}

	if (!bHasAnyActions)
	{
		MenuBuilder.BeginSection(TEXT("Empty"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("ContextMenu_NA", "N/A"),
				LOCTEXT("ContextMenu_NA_Desc", "No action available."),
				FSlateIcon(),
				FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([](){ return false; })),
				NAME_None,
				EUserInterfaceActionType::Button
			);
		}
		MenuBuilder.EndSection();
	}

	TSharedRef<SWidget> MenuWidget = MenuBuilder.MakeWidget();

	FWidgetPath EventPath = MouseEvent.GetEventPath() != nullptr ? *MouseEvent.GetEventPath() : FWidgetPath();
	const FVector2f ScreenSpacePosition = MouseEvent.GetScreenSpacePosition();
	FSlateApplication::Get().PushMenu(SharedThis(this), EventPath, MenuWidget, ScreenSpacePosition, FPopupTransitionEffect::ContextMenu);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::CreateTrackLocationMenu(FMenuBuilder& MenuBuilder, TSharedRef<FBaseTimingTrack> Track)
{
	if (EnumHasAnyFlags(Track->GetValidLocations(), ETimingTrackLocation::TopDocked))
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("TrackLocationMenu_DockToTop", "Top Docked"),
			LOCTEXT("TrackLocationMenu_DockToTop_Desc", "Dock this track to the top."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBaseTimingView::ChangeTrackLocation, Track, ETimingTrackLocation::TopDocked),
				FCanExecuteAction::CreateSP(this, &SBaseTimingView::CanChangeTrackLocation, Track, ETimingTrackLocation::TopDocked),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CheckTrackLocation, Track, ETimingTrackLocation::TopDocked)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}

	if (EnumHasAnyFlags(Track->GetValidLocations(), ETimingTrackLocation::Scrollable))
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("TrackLocationMenu_MoveToScrollable", "Scrollable"),
			LOCTEXT("TrackLocationMenu_MoveToScrollable_Desc", "Move this track to the list of scrollable tracks."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBaseTimingView::ChangeTrackLocation, Track, ETimingTrackLocation::Scrollable),
				FCanExecuteAction::CreateSP(this, &SBaseTimingView::CanChangeTrackLocation, Track, ETimingTrackLocation::Scrollable),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CheckTrackLocation, Track, ETimingTrackLocation::Scrollable)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}

	if (EnumHasAnyFlags(Track->GetValidLocations(), ETimingTrackLocation::BottomDocked))
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("TrackLocationMenu_DockToBottom", "Bottom Docked"),
			LOCTEXT("TrackLocationMenu_DockToBottom_Desc", "Dock this track to the bottom."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBaseTimingView::ChangeTrackLocation, Track, ETimingTrackLocation::BottomDocked),
				FCanExecuteAction::CreateSP(this, &SBaseTimingView::CanChangeTrackLocation, Track, ETimingTrackLocation::BottomDocked),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CheckTrackLocation, Track, ETimingTrackLocation::BottomDocked)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}

	if (EnumHasAnyFlags(Track->GetValidLocations(), ETimingTrackLocation::Foreground))
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("TrackLocationMenu_MoveToForeground", "Foreground"),
			LOCTEXT("TrackLocationMenu_MoveToForeground_Desc", "Move this track to the list of foreground tracks."),
			FSlateIcon(),
			FUIAction(
				FExecuteAction::CreateSP(this, &SBaseTimingView::ChangeTrackLocation, Track, ETimingTrackLocation::Foreground),
				FCanExecuteAction::CreateSP(this, &SBaseTimingView::CanChangeTrackLocation, Track, ETimingTrackLocation::Foreground),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CheckTrackLocation, Track, ETimingTrackLocation::Foreground)),
			NAME_None,
			EUserInterfaceActionType::Button
		);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::EnumerateAllTracks(TFunctionRef<bool(const TSharedPtr<FBaseTimingTrack>&)> Callback)
{
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
	{
		if (!Callback(TrackPtr))
		{
			return;
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (!Callback(TrackPtr))
		{
			return;
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
	{
		if (!Callback(TrackPtr))
		{
			return;
		}
	}
	for (TSharedPtr<FBaseTimingTrack>& TrackPtr : ForegroundTracks)
	{
		if (!Callback(TrackPtr))
		{
			return;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation)
{
	if (EnumHasAnyFlags(Track->GetValidLocations(), NewLocation) &&
		Track->GetLocation() != NewLocation)
	{
		switch (Track->GetLocation())
		{
		case ETimingTrackLocation::Scrollable:
			ensure(RemoveScrollableTrack(Track));
			break;

		case ETimingTrackLocation::TopDocked:
			ensure(RemoveTopDockedTrack(Track));
			break;

		case ETimingTrackLocation::BottomDocked:
			ensure(RemoveBottomDockedTrack(Track));
			break;

		case ETimingTrackLocation::Foreground:
			ensure(RemoveForegroundTrack(Track));
			break;
		}

		switch (NewLocation)
		{
		case ETimingTrackLocation::Scrollable:
			AddScrollableTrack(Track);
			break;

		case ETimingTrackLocation::TopDocked:
			AddTopDockedTrack(Track);
			break;

		case ETimingTrackLocation::BottomDocked:
			AddBottomDockedTrack(Track);
			break;

		case ETimingTrackLocation::Foreground:
			AddForegroundTrack(Track);
			break;
		}

		HandleTrackVisibilityChanged();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CanChangeTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation NewLocation) const
{
	return EnumHasAnyFlags(Track->GetValidLocations(), NewLocation);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CheckTrackLocation(TSharedRef<FBaseTimingTrack> Track, ETimingTrackLocation Location) const
{
	return Track->GetLocation() == Location;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BindCommands()
{
	// Registered here, before an override registers a commands context that has FBaseTimingViewCommands as its parent.
	FBaseTimingViewCommands::Register();

	const FBaseTimingViewCommands& BaseCommands = FBaseTimingViewCommands::Get();

	CommandList = MakeShared<FUICommandList>();

	CommandList->MapAction(
		BaseCommands.AutoHideEmptyTracks,
		FExecuteAction::CreateSP(this, &SBaseTimingView::ToggleAutoHideEmptyTracks),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SBaseTimingView::IsAutoHideEmptyTracksEnabled));

	CommandList->MapAction(
		BaseCommands.PanningOnScreenEdges,
		FExecuteAction::CreateSP(this, &SBaseTimingView::TogglePanningOnScreenEdges),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SBaseTimingView::IsPanningOnScreenEdgesEnabled));

	CommandList->MapAction(
		BaseCommands.ToggleSmoothZooming,
		FExecuteAction::CreateSP(this, &SBaseTimingView::ToggleSmoothZooming),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SBaseTimingView::IsSmoothZoomingEnabled));

	CommandList->MapAction(
		BaseCommands.ToggleCompactMode,
		FExecuteAction::CreateSP(this, &SBaseTimingView::ToggleCompactMode),
		FCanExecuteAction(),
		FIsActionChecked::CreateSP(this, &SBaseTimingView::IsCompactModeEnabled));

	if (GraphTrack.IsValid())
	{
		CommandList->MapAction(
			BaseCommands.ShowMainGraphTrack,
			FExecuteAction::CreateSP(this, &SBaseTimingView::ShowHideGraphTrack_Execute),
			FCanExecuteAction::CreateLambda([] { return true; }),
			FIsActionChecked::CreateSP(this, &SBaseTimingView::ShowHideGraphTrack_IsChecked));
	}

	CommandList->MapAction(
		BaseCommands.QuickFind,
		FExecuteAction::CreateSP(this, &SBaseTimingView::QuickFind_Execute),
		FCanExecuteAction::CreateSP(this, &SBaseTimingView::QuickFind_CanExecute));

	for (const TSharedRef<ITimingViewFeature>& Feature : Features)
	{
		Feature->BindCommands(SharedThis(this), *CommandList);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::AddFeature(TSharedRef<ITimingViewFeature> InFeature)
{
	Features.Add(InFeature);

	if (CommandList.IsValid())
	{
		InFeature->BindCommands(SharedThis(this), *CommandList);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetAutoScroll(bool bOnOff)
{
	bAutoScroll = bOnOff;

	if (bAutoScroll)
	{
		CancelAutoZooming();
	}

	// Persistent option.
	SaveSetting(ESetting::AutoScroll, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetAutoScrollFrameAlignment(int32 FrameType)
{
	AutoScrollFrameAlignment = FrameType;

	// Persistent option.
	SaveSetting(ESetting::AutoScrollFrameAlignment, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CompareAutoScrollFrameAlignment(int32 FrameType) const
{
	return AutoScrollFrameAlignment == FrameType;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetAutoScrollViewportOffset(double Percent)
{
	AutoScrollViewportOffsetPercent = Percent;

	// Persistent option.
	SaveSetting(ESetting::AutoScrollViewportOffsetPercent, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CompareAutoScrollViewportOffset(double Percent) const
{
	return AutoScrollViewportOffsetPercent == Percent;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetAutoScrollDelay(double Delay)
{
	AutoScrollMinDelay = Delay;

	// Persistent option.
	SaveSetting(ESetting::AutoScrollMinDelay, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CompareAutoScrollDelay(double Delay) const
{
	return AutoScrollMinDelay == Delay;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ApplyAutoScroll()
{
	const double ViewportDuration = Viewport.GetEndTime() - Viewport.GetStartTime(); // width of the viewport in [seconds]
	const double AutoScrollViewportOffsetTime = ViewportDuration * AutoScrollViewportOffsetPercent;

	// By default, align the current session time with the right side of the viewport + offset.
	double MinStartTime = Viewport.GetMaxValidTime() - ViewportDuration + AutoScrollViewportOffsetTime;

	MinStartTime = AlignAutoScrollStartTime(MinStartTime);

	ScrollAtTime(MinStartTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

double SBaseTimingView::EnforceHorizontalScrollLimits(const double InStartTime)
{
	double NewStartTime = InStartTime;

	double MinT, MaxT;
	Viewport.GetHorizontalScrollLimits(MinT, MaxT);

	if (NewStartTime > MaxT)
	{
		NewStartTime = MaxT;
		OverscrollRight = 1.0f;
	}

	if (NewStartTime < MinT)
	{
		NewStartTime = MinT;
		OverscrollLeft = 1.0f;
	}

	return NewStartTime;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

float SBaseTimingView::EnforceVerticalScrollLimits(const float InScrollPosY)
{
	float NewScrollPosY = InScrollPosY;

	const float DY = Viewport.GetScrollHeight() - Viewport.GetScrollableAreaHeight();
	const float MinY = FMath::Min(DY, 0.0f);
	const float MaxY = DY - MinY;

	if (NewScrollPosY > MaxY)
	{
		NewScrollPosY = MaxY;
		OverscrollBottom = 1.0f;
	}

	if (NewScrollPosY < MinY)
	{
		NewScrollPosY = MinY;
		OverscrollTop = 1.0f;
	}

	return NewScrollPosY;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::HorizontalScrollBar_OnUserScrolled(float ScrollOffset)
{
	// Disable auto-scroll if user starts scrolling with horizontal scrollbar.
	SetAutoScroll(false);

	CancelAutoZooming();

	Viewport.OnUserScrolled(HorizontalScrollBar, ScrollOffset);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateHorizontalScrollBar()
{
	Viewport.UpdateScrollBar(HorizontalScrollBar);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::VerticalScrollBar_OnUserScrolled(float ScrollOffset)
{
	Viewport.OnUserScrolledY(VerticalScrollBar, ScrollOffset);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateVerticalScrollBar()
{
	Viewport.UpdateScrollBarY(VerticalScrollBar);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ScrollAtPosY(float ScrollPosY)
{
	if (ScrollPosY != Viewport.GetScrollPosY())
	{
		Viewport.SetScrollPosY(ScrollPosY);
		UpdateVerticalScrollBar();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BringIntoViewY(float InTopScrollY, float InBottomScrollY)
{
	const float ScrollY = Viewport.GetScrollPosY();
	const float ScrollH = Viewport.GetScrollableAreaHeight();
	if (ScrollY > InTopScrollY)
	{
		ScrollAtPosY(InTopScrollY);
	}
	else if (ScrollY + ScrollH < InBottomScrollY)
	{
		ScrollAtPosY(FMath::Min(InTopScrollY, InBottomScrollY - ScrollH));
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BringScrollableTrackIntoView(const FBaseTimingTrack& InTrack)
{
	if (ensure(InTrack.GetLocation() == ETimingTrackLocation::Scrollable))
	{
		const float TopScrollY = InTrack.GetPosY() + Viewport.GetScrollPosY() - Viewport.GetTopOffset() - Viewport.GetPosY();
		BringIntoViewY(TopScrollY, TopScrollY + InTrack.GetHeight());
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BringScrollableTrackIntoViewDelayed(TSharedPtr<FBaseTimingTrack> Track, int32 LaneDepth)
{
	DelayedVisibleTrack = Track;
	DelayedVisibleTrackLaneDepth = LaneDepth;
	DelayedVisibleTrackCounter = 3;
	DelayedVisibleTrackLastScrollHeight = 0.0f;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ScrollAtTime(double StartTime)
{
	if (Viewport.ScrollAtTime(StartTime))
	{
		UpdateHorizontalScrollBar();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::CenterOnTimeInterval(double IntervalStartTime, double IntervalDuration)
{
	CancelAutoZooming();
	if (Viewport.CenterOnTimeInterval(IntervalStartTime, IntervalDuration))
	{
		Viewport.EnforceHorizontalScrollLimits(1.0); // 1.0 is to disable interpolation
		UpdateHorizontalScrollBar();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ZoomOnTimeInterval(double IntervalStartTime, double IntervalDuration)
{
	CancelAutoZooming();
	if (Viewport.ZoomOnTimeInterval(IntervalStartTime, IntervalDuration))
	{
		Viewport.EnforceHorizontalScrollLimits(1.0); // 1.0 is to disable interpolation
		UpdateHorizontalScrollBar();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

double SBaseTimingView::Interpolate(double Value, double Origin, double Target, double SpeedFactor, double Tolerance)
{
	const double Dist = Target - Origin;
	if (FMath::IsNearlyZero(Dist))
	{
		return Target;
	}

	// CurrentInterpFactor = (Value - Origin) / Dist
	// NewInterpFactor = Clamp(CurrentInterpFactor + SpeedFactor, 0.0, 1.0)
	// NewValue = Origin + Dist * NewInterpFactor
	double NewValue = Origin + Dist * FMath::Clamp((Value - Origin) / Dist + SpeedFactor, 0.0, 1.0);

	if (FMath::Abs(Target - NewValue) < Tolerance)
	{
		return Target;
	}

	return NewValue;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateAutoZooming(double InDeltaTime)
{
	if (bIsAutoZooming)
	{
		const double SpeedFactor = 0.1 * 60.0 * InDeltaTime; // = 10% @ 60fps [%]
		const double ToleranceScaleX = Viewport.GetMinScaleX(); // minimum increment is MinScaleX [px/s]
		const double NewScaleX = Interpolate(Viewport.GetScaleX(), ZoomOriginScaleX, ZoomTargetScaleX, SpeedFactor, ToleranceScaleX);

		if (Viewport.ZoomWithFixedX(NewScaleX, ZoomFixedX))
		{
			UpdateHorizontalScrollBar();
		}
		else
		{
			bIsAutoZooming = false;
			ZoomOriginScaleX = 0.0;
			ZoomTargetScaleX = 0.0;
			ZoomFixedX = 0.0f;
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::CancelAutoZooming()
{
	if (bIsAutoZooming)
	{
		if (Viewport.ZoomWithFixedX(ZoomTargetScaleX, ZoomFixedX))
		{
			UpdateHorizontalScrollBar();
		}
		bIsAutoZooming = false;
		ZoomOriginScaleX = 0.0;
		ZoomTargetScaleX = 0.0;
		ZoomFixedX = 0.0f;
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::BringIntoView(double StartTime, double EndTime)
{
	CancelAutoZooming();

	EndTime = Viewport.RestrictEndTime(EndTime);

	// Increase interval with 8% (of view size) on each side.
	const double DT = Viewport.GetDuration() * 0.08;
	StartTime -= DT;
	EndTime += DT;

	double NewStartTime = Viewport.GetStartTime();

	if (EndTime > Viewport.GetEndTime())
	{
		NewStartTime += EndTime - Viewport.GetEndTime();
	}

	if (StartTime < NewStartTime)
	{
		NewStartTime = StartTime;
	}

	ScrollAtTime(NewStartTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectTimeInterval(double IntervalStartTime, double IntervalDuration)
{
	SelectionStartTime = IntervalStartTime;
	SelectionEndTime = IntervalStartTime + IntervalDuration;

	SnapTimeInterval(SelectionStartTime, SelectionEndTime);

	LastSelectionType = ESelectionType::TimeRange;
	RaiseSelectionChanged();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::RaiseSelectionChanging()
{
	OnSelectionChangedDelegate.Broadcast(Timing::ETimeChangedFlags::Interactive, SelectionStartTime, SelectionEndTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::RaiseSelectionChanged()
{
	OnSelectionChangedDelegate.Broadcast(Timing::ETimeChangedFlags::None, SelectionStartTime, SelectionEndTime);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::RaiseTimeMarkerChanging(TSharedRef<FTimeMarker> InTimeMarker)
{
	if (InTimeMarker == DefaultTimeMarker)
	{
		const double Time = DefaultTimeMarker->GetTime();
		OnTimeMarkerChangedDelegate.Broadcast(Timing::ETimeChangedFlags::Interactive, Time);
	}
	OnCustomTimeMarkerChangedDelegate.Broadcast(Timing::ETimeChangedFlags::Interactive, InTimeMarker);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::RaiseTimeMarkerChanged(TSharedRef<FTimeMarker> InTimeMarker)
{
	if (InTimeMarker == DefaultTimeMarker)
	{
		const double Time = DefaultTimeMarker->GetTime();
		OnTimeMarkerChangedDelegate.Broadcast(Timing::ETimeChangedFlags::None, Time);
	}
	OnCustomTimeMarkerChangedDelegate.Broadcast(Timing::ETimeChangedFlags::None, InTimeMarker);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

double SBaseTimingView::GetTimeMarker() const
{
	return DefaultTimeMarker->GetTime();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetTimeMarker(double InMarkerTime)
{
	DefaultTimeMarker->SetTime(InMarkerTime);
	RaiseTimeMarkerChanged(DefaultTimeMarker);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::AddOverlayWidget(const TSharedRef<SWidget>& InWidget)
{
	if (ExtensionOverlay.IsValid())
	{
		ExtensionOverlay->AddSlot()
		[
			InWidget
		];
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetAndCenterOnTimeMarker(double Time)
{
	SetTimeMarker(Time);

	double MinT, MaxT;
	Viewport.GetHorizontalScrollLimits(MinT, MaxT);
	const double ViewportDuration = Viewport.GetDuration();
	MinT += ViewportDuration / 2;
	MaxT += ViewportDuration / 2;
	Time = FMath::Clamp<double>(Time, MinT, MaxT);

	Time = Viewport.AlignTimeToPixel(Time);
	CenterOnTimeInterval(Time, 0.0);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectToTimeMarker(double InTimeMarker)
{
	const double TimeMarker = GetTimeMarker();
	if (TimeMarker < InTimeMarker)
	{
		SelectTimeInterval(TimeMarker, InTimeMarker - TimeMarker);
	}
	else
	{
		SelectTimeInterval(InTimeMarker, TimeMarker - InTimeMarker);
	}

	SetTimeMarker(InTimeMarker);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TSharedPtr<FBaseTimingTrack> SBaseTimingView::GetTrackAt(float InPosX, float InPosY) const
{
	TSharedPtr<FBaseTimingTrack> FoundTrack;

	if (InPosY < Viewport.GetPosY())
	{
		// above viewport
	}
	else if (InPosY < Viewport.GetPosY() + Viewport.GetTopOffset())
	{
		// Top Docked Tracks
		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : TopDockedTracks)
		{
			const FBaseTimingTrack& Track = *TrackPtr;
			if (TrackPtr->IsVisible())
			{
				if (InPosY >= Track.GetPosY() && InPosY < Track.GetPosY() + Track.GetHeight())
				{
					FoundTrack = TrackPtr;
					break;
				}
			}
		}
	}
	else if (InPosY < Viewport.GetPosY() + Viewport.GetHeight() - Viewport.GetBottomOffset())
	{
		// Scrollable Tracks
		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
		{
			const FBaseTimingTrack& Track = *TrackPtr;
			if (Track.IsVisible())
			{
				if (InPosY >= Track.GetPosY() && InPosY < Track.GetPosY() + Track.GetHeight())
				{
					FoundTrack = TrackPtr;
					break;
				}
			}
		}
	}
	else if (InPosY < Viewport.GetPosY() + Viewport.GetHeight())
	{
		// Bottom Docked Tracks
		for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : BottomDockedTracks)
		{
			const FBaseTimingTrack& Track = *TrackPtr;
			if (TrackPtr->IsVisible())
			{
				if (InPosY >= Track.GetPosY() && InPosY < Track.GetPosY() + Track.GetHeight())
				{
					FoundTrack = TrackPtr;
					break;
				}
			}
		}
	}
	else
	{
		// below viewport
	}

	return FoundTrack;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static bool EventBelongsToTrack(const ITimingEvent& Event, const FBaseTimingTrack* Track)
{
	if (Track == nullptr)
	{
		return false;
	}

	for (const TSharedRef<FBaseTimingTrack>& ChildTrack : Track->GetChildTracks())
	{
		if (EventBelongsToTrack(Event, &*ChildTrack))
		{
			return true;
		}
	}

	return &Event.GetTrack().Get() == Track;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateHoveredTimingEvent(float InMousePosX, float InMousePosY)
{
	TSharedPtr<FBaseTimingTrack> NewHoveredTrack = GetTrackAt(InMousePosX, InMousePosY);
	if (NewHoveredTrack != HoveredTrack)
	{
		HoveredTrack = NewHoveredTrack;
		OnHoveredTrackChangedDelegate.Broadcast(HoveredTrack);
	}

	TSharedPtr<const ITimingEvent> NewHoveredEvent;
	if (HoveredTrack.IsValid())
	{
		FStopwatch Stopwatch;
		Stopwatch.Start();

		NewHoveredEvent = HoveredTrack->GetEvent(InMousePosX, InMousePosY, Viewport);

		Stopwatch.Stop();
		const double DT = Stopwatch.GetAccumulatedTime();
		if (DT > 0.001)
		{
			UE_LOGF(LogInsights, Log, "HoveredTrack [%g, %g] GetEvent: %.1f ms", InMousePosX, InMousePosY, DT * 1000.0);
		}
	}

	if (NewHoveredEvent.IsValid())
	{
		if (!HoveredEvent.IsValid() || !NewHoveredEvent->Equals(*HoveredEvent))
		{
			FStopwatch Stopwatch;
			Stopwatch.Start();

			HoveredEvent = NewHoveredEvent;
			ensure(EventBelongsToTrack(*HoveredEvent, HoveredTrack.Get()));
			HoveredTrack->UpdateEventStats(const_cast<ITimingEvent&>(*HoveredEvent));

			Stopwatch.Update();
			const double T1 = Stopwatch.GetAccumulatedTime();

			HoveredTrack->InitTooltip(Tooltip, *HoveredEvent);

			Stopwatch.Update();
			const double T2 = Stopwatch.GetAccumulatedTime();

			OnHoveredEventChangedDelegate.Broadcast(HoveredEvent);

			Stopwatch.Update();
			const double T3 = Stopwatch.GetAccumulatedTime();
			if (T3 > 0.001)
			{
				UE_LOGF(LogInsights, Log, "HoveredTrack [%g, %g] Tooltip: %.1f ms (%.1f + %.1f + %.1f)",
					InMousePosX, InMousePosY, T3 * 1000.0, T1 * 1000.0, (T2 - T1) * 1000.0, (T3 - T2) * 1000.0);
			}
		}
		Tooltip.SetDesiredOpacity(1.0f);
	}
	else
	{
		if (HoveredEvent.IsValid())
		{
			HoveredEvent.Reset();
			OnHoveredEventChangedDelegate.Broadcast(HoveredEvent);
		}
		Tooltip.SetDesiredOpacity(0.0f);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::OnSelectedTimingEventChanged()
{
	if (SelectedEvent.IsValid())
	{
		SelectedEvent->GetTrack()->UpdateEventStats(const_cast<ITimingEvent&>(*SelectedEvent));
		SelectedEvent->GetTrack()->OnEventSelected(*SelectedEvent);

		OnTimingEventSelected(*SelectedEvent);
	}

	OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectHoveredTimingTrack()
{
	SelectTimingTrack(HoveredTrack, false);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectHoveredTimingEvent()
{
	SelectTimingEvent(HoveredEvent, false, false);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectTimingTrack(const TSharedPtr<FBaseTimingTrack> InTrack, bool bBringTrackIntoView)
{
	if (SelectedTrack != InTrack)
	{
		SelectedTrack = InTrack;

		if (SelectedTrack.IsValid())
		{
			if (bBringTrackIntoView &&
				SelectedTrack->GetLocation() == ETimingTrackLocation::Scrollable)
			{
				TSharedPtr<FBaseTimingTrack> ParentTrack = SelectedTrack->GetParentTrack().Pin();
				if (ParentTrack.IsValid())
				{
					BringScrollableTrackIntoView(*ParentTrack);
				}
				else
				{
					BringScrollableTrackIntoView(*SelectedTrack);
				}
			}
		}

		OnSelectedTrackChangedDelegate.Broadcast(SelectedTrack);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectTimingEvent(const TSharedPtr<const ITimingEvent> InEvent, bool bBringEventIntoViewHorizontally, bool bBringEventIntoViewVertically)
{
	if (SelectedEvent != InEvent)
	{
		SelectedEvent = InEvent;

		if (SelectedEvent.IsValid())
		{
			LastSelectionType = ESelectionType::TimingEvent;
			if (bBringEventIntoViewHorizontally)
			{
				BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			}
			if (bBringEventIntoViewVertically)
			{
				bBringSelectedEventIntoViewVerticallyOnNextTick = true;
				// We need the layout to be calculated in one frame, no animations, otherwise the event might not be in view at the end of the animation.
				Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::VLayoutChanged);
			}
		}

		OnSelectedTimingEventChanged();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectLeftTimingEvent()
{
	if (SelectedEvent.IsValid())
	{
		const uint32 Depth = SelectedEvent->GetDepth();
		const double StartTime = SelectedEvent->GetStartTime();
		const double EndTime = SelectedEvent->GetEndTime();

		auto EventFilter = [Depth, StartTime, EndTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
		{
			return EventDepth == Depth
				&& (EventStartTime < StartTime || EventEndTime < EndTime);
		};

		const TSharedPtr<const ITimingEvent> LeftEvent = SelectedEvent->GetTrack()->SearchEvent(
			FTimingEventSearchParameters(0.0, StartTime, ETimingEventSearchFlags::SearchAll, EventFilter));

		if (LeftEvent.IsValid())
		{
			SelectedEvent = LeftEvent;
			BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			OnSelectedTimingEventChanged();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectRightTimingEvent()
{
	if (SelectedEvent.IsValid())
	{
		const uint32 Depth = SelectedEvent->GetDepth();
		const double StartTime = SelectedEvent->GetStartTime();
		const double EndTime = SelectedEvent->GetEndTime();

		auto EventFilter = [Depth, StartTime, EndTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
		{
			return EventDepth == Depth
				&& (EventStartTime > StartTime || EventEndTime > EndTime);
		};

		const TSharedPtr<const ITimingEvent> RightEvent = SelectedEvent->GetTrack()->SearchEvent(
			FTimingEventSearchParameters(EndTime, Viewport.GetMaxValidTime(), ETimingEventSearchFlags::StopAtFirstMatch, EventFilter));

		if (RightEvent.IsValid())
		{
			SelectedEvent = RightEvent;
			BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			OnSelectedTimingEventChanged();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectUpTimingEvent()
{
	if (SelectedEvent.IsValid() &&
		SelectedEvent->GetDepth() > 0)
	{
		const uint32 Depth = SelectedEvent->GetDepth() - 1;
		const double StartTime = SelectedEvent->GetStartTime();
		const double EndTime = SelectedEvent->GetEndTime();

		auto EventFilter = [Depth, StartTime, EndTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
		{
			return EventDepth == Depth
				&& EventStartTime <= EndTime
				&& EventEndTime >= StartTime;
		};

		const TSharedPtr<const ITimingEvent> UpEvent = SelectedEvent->GetTrack()->SearchEvent(
			FTimingEventSearchParameters(StartTime, EndTime, ETimingEventSearchFlags::StopAtFirstMatch, EventFilter));

		if (UpEvent.IsValid())
		{
			SelectedEvent = UpEvent;
			BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			OnSelectedTimingEventChanged();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SelectDownTimingEvent()
{
	if (SelectedEvent.IsValid())
	{
		const uint32 Depth = SelectedEvent->GetDepth() + 1;
		const double StartTime = SelectedEvent->GetStartTime();
		const double EndTime = SelectedEvent->GetEndTime();
		double LargestDuration = 0.0;

		auto EventFilter = [Depth, StartTime, EndTime, &LargestDuration](double EventStartTime, double EventEndTime, uint32 EventDepth)
		{
			const double Duration = EventEndTime - EventStartTime;
			return Duration > LargestDuration
				&& EventDepth == Depth
				&& EventStartTime <= EndTime
				&& EventEndTime >= StartTime;
		};

		auto EventMatched = [&LargestDuration](double EventStartTime, double EventEndTime, uint32 EventDepth)
		{
			const double Duration = EventEndTime - EventStartTime;
			LargestDuration = Duration;
		};

		const TSharedPtr<const ITimingEvent> DownEvent = SelectedEvent->GetTrack()->SearchEvent(
			FTimingEventSearchParameters(StartTime, EndTime, ETimingEventSearchFlags::SearchAll, EventFilter, EventMatched));

		if (DownEvent.IsValid())
		{
			SelectedEvent = DownEvent;
			BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			OnSelectedTimingEventChanged();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FrameSelection()
{
	double StartTime, EndTime;

	ESelectionType Type = ESelectionType::None;

	if (LastSelectionType == ESelectionType::TimingEvent)
	{
		// Try framing the selected timing event.
		if (SelectedEvent.IsValid())
		{
			Type = ESelectionType::TimingEvent;
		}

		// Next time, try framing the selected time range.
		LastSelectionType = ESelectionType::TimeRange;
	}
	else if (LastSelectionType == ESelectionType::TimeRange)
	{
		// Try framing the selected time range.
		if (SelectionEndTime > SelectionStartTime)
		{
			Type = ESelectionType::TimeRange;
		}

		// Next time, try framing the selected timing event.
		LastSelectionType = ESelectionType::TimingEvent;
	}

	// If no last selection or last selection is empty...
	if (LastSelectionType == ESelectionType::None || Type == ESelectionType::None)
	{
		// First, try framing the selected timing event...
		if (SelectedEvent.IsValid())
		{
			Type = ESelectionType::TimingEvent;
		}
		else // ...otherwise, try framing the selected time range
		{
			Type = ESelectionType::TimeRange;
		}
	}

	if (Type == ESelectionType::TimingEvent)
	{
		// Frame the selected event.
		StartTime = SelectedEvent->GetStartTime();
		EndTime = Viewport.RestrictEndTime(SelectedEvent->GetEndTime());
		if (EndTime == StartTime)
		{
			EndTime += 1.0 / Viewport.GetScaleX(); // +1px
		}
		if (SelectedEvent->GetTrack()->GetLocation() == ETimingTrackLocation::Scrollable)
		{
			BringScrollableTrackIntoView(*SelectedEvent->GetTrack());
		}
	}
	else
	{
		// Frame the selected time range.
		StartTime = SelectionStartTime;
		EndTime = Viewport.RestrictEndTime(SelectionEndTime);
	}

	if (EndTime > StartTime)
	{
		CancelAutoZooming();
		const double Duration = EndTime - StartTime;
		if (Viewport.ZoomOnTimeInterval(StartTime - Duration * 0.1, Duration * 1.2))
		{
			UpdateHorizontalScrollBar();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SetEventFilter(const TSharedPtr<ITimingEventFilter> InEventFilter)
{
	TimingEventFilter = InEventFilter;
	Viewport.AddDirtyFlags(ETimingTrackViewportDirtyFlags::HInvalidated);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsFilterByEventType(const uint64 EventType) const
{
	if (TimingEventFilter.IsValid() &&
		TimingEventFilter->Is<FTimingEventFilterByEventType>())
	{
		const FTimingEventFilterByEventType& EventFilterByEventType = TimingEventFilter->As<FTimingEventFilterByEventType>();
		return EventFilterByEventType.GetEventType() == EventType;
	}

	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakeAutoScrollOptionsMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);
	MenuBuilder.SetSearchable(false);

	MenuBuilder.BeginSection("Alignment", LOCTEXT("AutoScrollOptionsMenu_Section_Alignment", "Alignment"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollNoFrameAlignment", "None"),
			LOCTEXT("AutoScrollNoFrameAlignment_Tooltip", "Disables the frame alignment (when auto-scrolling)."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollFrameAlignment, -1),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollFrameAlignment, -1)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollAlignWithGameFrames", "Game Frames"),
			LOCTEXT("AutoScrollAlignWithGameFrames_Tooltip", "Aligns the viewport's center position with the start time of a Game frame (when auto-scrolling)."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollFrameAlignment, (int32)TraceFrameType_Game),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollFrameAlignment, (int32)TraceFrameType_Game)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollAlignWithRenderingFrames", "Rendering Frames"),
			LOCTEXT("AutoScrollAlignWithRenderingFrames_Tooltip", "Aligns the viewport's center position with the start time of a Rendering frame (when auto-scrolling)."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollFrameAlignment, (int32)TraceFrameType_Rendering),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollFrameAlignment, (int32)TraceFrameType_Rendering)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("ViewportOffset", LOCTEXT("AutoScrollOptionsMenu_Section_ViewportOffset", "Viewport Offset"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollViewportOffset-10", "-10%"),
			LOCTEXT("AutoScrollViewportOffset-10_Tooltip", "Sets the viewport offset to -10% (i.e. backward) of the viewport's width (when auto-scrolling).\nAvoids flickering as the end of the session will be outside of the viewport."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollViewportOffset, -0.1),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollViewportOffset, -0.1)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollViewportOffset0", "0"),
			LOCTEXT("AutoScrollViewportOffset0_Tooltip", "Sets the viewport offset to 0 (when auto-scrolling).\nThe right side of the viewport will correspond to the current session time."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollViewportOffset, 0.0),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollViewportOffset, 0.0)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollViewportOffset+10", "+10%"),
			LOCTEXT("AutoScrollViewportOffset+10_Tooltip", "Sets the viewport offset to +10% (i.e. forward) of the viewport's width (when auto-scrolling).\nAllows 10% empty space on the right side of the viewport."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollViewportOffset, +0.1),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollViewportOffset, +0.1)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			FUIAction(FExecuteAction(), FCanExecuteAction(), FIsActionChecked::CreateLambda(
				[this]() -> bool
				{
					return	AutoScrollViewportOffsetPercent != 0.0 &&
							AutoScrollViewportOffsetPercent != -0.1 &&
							AutoScrollViewportOffsetPercent != +0.1;
				})),
			SNew(SBox)
			.Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("ViewportOffsetCustomHint", "Custom"))
				.Text_Lambda([this]
				{
					const FString ValueStr = (AutoScrollViewportOffsetPercent == 0.0) ? FString(TEXT("0")) : FString::Printf(TEXT("%g%%"), AutoScrollViewportOffsetPercent * 100.0);
					return FText::FromString(ValueStr);
				})
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					double OffsetPercent = FCString::Atof(*InText.ToString());
					SetAutoScrollViewportOffset(OffsetPercent * 0.01);
				})
			],
			NAME_None,
			LOCTEXT("AutoScrollViewportOffsetCustom_Tooltip", "Sets a custom value for the viewport offset as percent from viewport's width (when auto-scrolling)."),
			EUserInterfaceActionType::RadioButton
		);
	}
	MenuBuilder.EndSection();

	MenuBuilder.BeginSection("Delay", LOCTEXT("AutoScrollOptionsMenu_Section_Delay", "Delay"));
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollDelay0", "0"),
			LOCTEXT("AutoScrollDelay0_Tooltip", "Sets the time delay of the auto-scroll update to 0."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollDelay, 0.0),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollDelay, 0.0)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollDelay300ms", "300ms"),
			LOCTEXT("AutoScrollDelay300ms_Tooltip", "Sets the time delay of the auto-scroll update to 300ms."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollDelay, 0.3),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollDelay, 0.3)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollDelay1s", "1s"),
			LOCTEXT("AutoScrollDelay1s_Tooltip", "Sets the time delay of the auto-scroll update to 1s."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollDelay, 1.0),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollDelay, 1.0)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			LOCTEXT("AutoScrollDelay3s", "3s"),
			LOCTEXT("AutoScrollDelay3s_Tooltip", "Sets the time delay of the auto-scroll update to 3s."),
			FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(this, &SBaseTimingView::SetAutoScrollDelay, 3.0),
				FCanExecuteAction(),
				FIsActionChecked::CreateSP(this, &SBaseTimingView::CompareAutoScrollDelay, 3.0)),
			NAME_None,
			EUserInterfaceActionType::RadioButton
		);

		MenuBuilder.AddMenuEntry(
			FUIAction(FExecuteAction(), FCanExecuteAction(), FIsActionChecked::CreateLambda(
				[this]() -> bool
				{
					return AutoScrollMinDelay != 0.0 &&
						   AutoScrollMinDelay != 0.3 &&
						   AutoScrollMinDelay != 1.0 &&
						   AutoScrollMinDelay != 3.0;
				})),
			SNew(SBox)
			.Padding(FMargin(0.0f, 0.0f, 12.0f, 0.0f))
			[
				SNew(SEditableTextBox)
				.HintText(LOCTEXT("AutoScrollDelayCustomHint", "Custom"))
				.Text_Lambda([this]
				{
					const FString ValueStr = (AutoScrollMinDelay == 0.0) ? FString(TEXT("0")) : FString::Printf(TEXT("%gs"), AutoScrollMinDelay);
					return FText::FromString(ValueStr);
				})
				.OnTextChanged_Lambda([this](const FText& InText)
				{
					double Delay = FCString::Atof(*InText.ToString());
					SetAutoScrollDelay(Delay);
				})
			],
			NAME_None,
			LOCTEXT("AutoScrollDelayCustom_Tooltip", "Sets a custom time delay (in seconds) for the auto-scroll update."),
			EUserInterfaceActionType::RadioButton
		);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakeAllTracksMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);
	MenuBuilder.SetSearchable(false);

	CreateAllTracksMenu(MenuBuilder);

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::CreateAllTracksMenu(FMenuBuilder& MenuBuilder)
{
	constexpr float MaxDesiredHeight = 24.0f + 8 * 18.0f;
	constexpr float MaxDesiredHeightScrollableTracks = 24.0f + 16 * 18.0f;
	constexpr float MinDesiredWidth = 300.0f;
	constexpr float MaxDesiredWidth = 300.0f;

	if (TopDockedTracks.Num() > 0)
	{
		MenuBuilder.BeginSection("TopDockedTracks", LOCTEXT("ContextMenu_Section_TopDockedTracks", "Top Docked Tracks"));
		MenuBuilder.AddWidget(
			SNew(SBox)
			.MaxDesiredHeight(MaxDesiredHeight)
			.MinDesiredWidth(MinDesiredWidth)
			.MaxDesiredWidth(MaxDesiredWidth)
			[
				SNew(STimingViewTrackList, SharedThis(this), ETimingTrackLocation::TopDocked)
			],
			FText(), true);

		MenuBuilder.EndSection();
	}

	if (ScrollableTracks.Num() > 0)
	{
		MenuBuilder.BeginSection("ScrollableTracks", LOCTEXT("ContextMenu_Section_ScrollableTracks", "Scrollable Tracks"));
		MenuBuilder.AddWidget(
			SNew(SBox)
			.Padding(FMargin(0.0f, 0.0f))
			.MaxDesiredHeight(MaxDesiredHeightScrollableTracks)
			.MinDesiredWidth(MinDesiredWidth)
			.MaxDesiredWidth(MaxDesiredWidth)
			[
				SNew(STimingViewTrackList, SharedThis(this), ETimingTrackLocation::Scrollable)
			],
			FText(), true);

		MenuBuilder.EndSection();
	}

	if (BottomDockedTracks.Num() > 0)
	{
		MenuBuilder.BeginSection("BottomDockedTracks", LOCTEXT("ContextMenu_Section_BottomDockedTracks", "Bottom Docked Tracks"));
		MenuBuilder.AddWidget(
			SNew(SBox)
			.MaxDesiredHeight(MaxDesiredHeight)
			.MinDesiredWidth(MinDesiredWidth)
			.MaxDesiredWidth(MaxDesiredWidth)
			[
				SNew(STimingViewTrackList, SharedThis(this), ETimingTrackLocation::BottomDocked)
			],
			FText(), true);

		MenuBuilder.EndSection();
	}

	if (ForegroundTracks.Num() > 0)
	{
		MenuBuilder.BeginSection("ForegroundTracks", LOCTEXT("ContextMenu_Section_ForegroundTracks", "Foreground Tracks"));
		MenuBuilder.AddWidget(
			SNew(SBox)
			.MaxDesiredHeight(MaxDesiredHeight)
			.MinDesiredWidth(MinDesiredWidth)
			.MaxDesiredWidth(MaxDesiredWidth)
			[
				SNew(STimingViewTrackList, SharedThis(this), ETimingTrackLocation::Foreground)
			],
			FText(), true);

		MenuBuilder.EndSection();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakeCpuGpuTracksFilterMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);

	// Let any plugin extend the GPU Tracks Filter menu.
	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->ExtendGpuTracksFilterMenu(*this, MenuBuilder);
		}
	}

	// Let any plugin extend the CPU Tracks Filter menu.
	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->ExtendCpuTracksFilterMenu(*this, MenuBuilder);
		}
	}

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakeOtherTracksFilterMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);

	const FBaseTimingViewCommands& Commands = FBaseTimingViewCommands::Get();

	if (GraphTrack.IsValid())
	{
		MenuBuilder.BeginSection("GraphTracks", LOCTEXT("ContextMenu_Section_GraphTracks", "Main Graph Track"));
		{
			MenuBuilder.AddMenuEntry(Commands.ShowMainGraphTrack);
		}
		MenuBuilder.EndSection();
	}

	// Let any plugin extend the Other Tracks Filter menu.
	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->ExtendOtherTracksFilterMenu(*this, MenuBuilder);
		}
	}

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::ShowHideGraphTrack_IsChecked() const
{
	return GraphTrack.IsValid() && GraphTrack->IsVisible();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ShowHideGraphTrack_Execute()
{
	if (GraphTrack.IsValid())
	{
		GraphTrack->ToggleVisibility();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakePluginTracksFilterMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);

	// Let any plugin extend the filter menu.
	for (Timing::ITimingViewExtender* Extender : GetExtenders())
	{
		if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
		{
			Extender->ExtendFilterMenu(*this, MenuBuilder);
		}
	}

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SWidget> SBaseTimingView::MakeViewModeMenu()
{
	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/true, CommandList);

	const FBaseTimingViewCommands& Commands = FBaseTimingViewCommands::Get();

	MenuBuilder.BeginSection("ViewMode", LOCTEXT("ContextMenu_Section_ViewMode", "View Mode"));
	{
		MenuBuilder.AddMenuEntry(Commands.ToggleCompactMode);
		MenuBuilder.AddMenuEntry(Commands.AutoHideEmptyTracks);
	}
	MenuBuilder.EndSection();

	ExtendViewModeMenu(MenuBuilder);

	MenuBuilder.BeginSection("Misc", LOCTEXT("ContextMenu_Section_Misc", "Misc Settings"));
	{
		MenuBuilder.AddMenuEntry(Commands.PanningOnScreenEdges);
		MenuBuilder.AddMenuEntry(Commands.ToggleSmoothZooming);
	}
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsCompactModeEnabled() const
{
	return Viewport.IsLayoutCompactModeEnabled();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ToggleCompactMode()
{
	Viewport.SwitchLayoutCompactMode();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsAutoHideEmptyTracksEnabled() const
{
	return (Viewport.GetLayout().TargetMinTimelineH == 0.0f);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ToggleAutoHideEmptyTracks()
{
	Viewport.ToggleLayoutMinTrackHeight();

	for (const TSharedPtr<FBaseTimingTrack>& TrackPtr : ScrollableTracks)
	{
		if (TrackPtr->Is<FTimingEventsTrack>())
		{
			TrackPtr->SetHeight(0.0f);
		}
	}

	// Persistent option.
	SaveSetting(ESetting::AutoHideEmptyTracks, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsPanningOnScreenEdgesEnabled() const
{
	return bAllowPanningOnScreenEdges;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::TogglePanningOnScreenEdges()
{
	bAllowPanningOnScreenEdges = !bAllowPanningOnScreenEdges;

	// Persistent option.
	SaveSetting(ESetting::AllowPanningOnScreenEdges, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsSmoothZoomingEnabled() const
{
	return bIsSmoothZoomingEnabled;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ToggleSmoothZooming()
{
	bIsSmoothZoomingEnabled = !bIsSmoothZoomingEnabled;

	// Persistent option.
	SaveSetting(ESetting::SmoothZooming, GetCurrentSettings());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::QuickFind_CanExecute() const
{
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::QuickFind_Execute()
{
	using namespace UE::Insights;

	LLM_SCOPE_BYTAG(Insights);

	if (!QuickFindVm.IsValid())
	{
		TSharedPtr<FFilterConfigurator> NewFilterConfigurator = MakeShared<FFilterConfigurator>();

		NewFilterConfigurator->Add(MakeShared<FFilter>(
			static_cast<int32>(EFilterField::StartTime),
			LOCTEXT("StartTime", "Start Time"),
			LOCTEXT("StartTime", "Start Time"),
			EFilterDataType::Double,
			MakeShared<FTimeFilterValueConverter>(),
			FFilterService::Get()->GetDoubleOperators()));

		NewFilterConfigurator->Add(MakeShared<FFilter>(
			static_cast<int32>(EFilterField::EndTime),
			LOCTEXT("EndTime", "End Time"),
			LOCTEXT("EndTime", "End Time"),
			EFilterDataType::Double,
			MakeShared<FTimeFilterValueConverter>(),
			FFilterService::Get()->GetDoubleOperators()));

		NewFilterConfigurator->Add(MakeShared<FFilter>(
			static_cast<int32>(EFilterField::Duration),
			LOCTEXT("Duration", "Duration"),
			LOCTEXT("Duration", "Duration"),
			EFilterDataType::Double,
			MakeShared<FTimeFilterValueConverter>(),
			FFilterService::Get()->GetDoubleOperators()));

		TSharedRef<FFilterWithSuggestions> TrackFilter = MakeShared<FFilterWithSuggestions>(
			static_cast<int32>(EFilterField::TrackName),
			LOCTEXT("Track", "Track"),
			LOCTEXT("Track", "Track"),
			EFilterDataType::String,
			nullptr,
			FFilterService::Get()->GetStringOperators());
		TrackFilter->SetCallback([this](const FString& Text, TArray<FString>& OutSuggestions)
		{
			this->PopulateTrackSuggestionList(Text, OutSuggestions);
		});
		NewFilterConfigurator->Add(TrackFilter);

		ExtendQuickFindFilters(*NewFilterConfigurator);

		for (Timing::ITimingViewExtender* Extender : GetExtenders())
		{
			if (!bIsSimplifiedMode || Extender->IsAllowedInSimplifiedMode())
			{
				Extender->AddQuickFindFilters(NewFilterConfigurator);
			}
		}

		QuickFindVm = MakeShared<FQuickFind>(NewFilterConfigurator);
		constexpr bool bUseCustomFilter = false;
		QuickFindVm->GetOnFindFirstEvent().AddSP(this, &SBaseTimingView::FindFirstEvent, bUseCustomFilter);
		QuickFindVm->GetOnFindPreviousEvent().AddSP(this, &SBaseTimingView::FindPrevEvent, bUseCustomFilter);
		QuickFindVm->GetOnFindNextEvent().AddSP(this, &SBaseTimingView::FindNextEvent, bUseCustomFilter);
		QuickFindVm->GetOnFindLastEvent().AddSP(this, &SBaseTimingView::FindLastEvent, bUseCustomFilter);
		QuickFindVm->GetOnFindMaxEvent().AddSP(this, &SBaseTimingView::FindMaxEvent);
		QuickFindVm->GetOnFindMinEvent().AddSP(this, &SBaseTimingView::FindMinEvent);
		QuickFindVm->GetOnFilterAllEvent().AddSP(this, &SBaseTimingView::FilterAllTracks);
		QuickFindVm->GetOnClearFiltersEvent().AddSP(this, &SBaseTimingView::ClearFilters);
	}

	SAssignNew(QuickFindWidgetSharedPtr, SQuickFind, QuickFindVm);

	if (FGlobalTabmanager::Get()->HasTabSpawner(QuickFindTabId))
	{
		FGlobalTabmanager::Get()->TryInvokeTab(QuickFindTabId);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SDockTab> SBaseTimingView::SpawnQuickFindTab(const FSpawnTabArgs& Args)
{
	const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab);

	const TSharedPtr<SWindow>& OwnerWindow = Args.GetOwnerWindow();
	if (OwnerWindow.IsValid() && OwnerWindow != FSlateApplication::Get().FindWidgetWindow(SharedThis(this)))
	{
		TSharedPtr<SWindow> TopmostAncestor = OwnerWindow->GetTopmostAncestor();
		if (TopmostAncestor != OwnerWindow)
		{
			const FVector2f DPIProbePoint = TopmostAncestor->GetPositionInScreen() + FVector2f(10.0f, 10.0f);
			const float LocalDPIScaleFactor = FPlatformApplicationMisc::GetDPIScaleFactorAtPoint(static_cast<float>(DPIProbePoint.X), static_cast<float>(DPIProbePoint.Y));
			OwnerWindow->Resize(FVector2f(600 * LocalDPIScaleFactor, 400 * LocalDPIScaleFactor));
		}
	}

	if (!QuickFindWidgetSharedPtr.IsValid())
	{
		return DockTab;
	}

	DockTab->SetContent(QuickFindWidgetSharedPtr.ToSharedRef());
	QuickFindWidgetSharedPtr->SetParentTab(DockTab);
	QuickFindWidgetWeakPtr = QuickFindWidgetSharedPtr;
	QuickFindWidgetSharedPtr.Reset();
	return DockTab;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::CanSpawnQuickFindTab(const FSpawnTabArgs& Args) const
{
	// The tab has no content of its own, so it cannot be spawned by layout restore.
	return QuickFindWidgetSharedPtr.IsValid();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::CloseQuickFindTab()
{
	TSharedPtr<SQuickFind> QuickFindWidget = QuickFindWidgetWeakPtr.Pin();
	if (QuickFindWidget)
	{
		TSharedPtr<SDockTab> QuickFindTab = QuickFindWidget->GetParentTab().Pin();
		if (QuickFindTab.IsValid())
		{
			QuickFindTab->RequestCloseTab();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::HandleTrackVisibilityChanged()
{
	if (HoveredTrack.IsValid())
	{
		HoveredTrack.Reset();
		OnHoveredTrackChangedDelegate.Broadcast(HoveredTrack);
	}
	if (HoveredEvent.IsValid())
	{
		HoveredEvent.Reset();
		OnHoveredEventChangedDelegate.Broadcast(HoveredEvent);
	}
	if (SelectedTrack.IsValid())
	{
		SelectedTrack.Reset();
		OnSelectedTrackChangedDelegate.Broadcast(SelectedTrack);
	}
	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}
	Tooltip.SetDesiredOpacity(0.0f);

	OnTrackVisibilityChangedDelegate.Broadcast();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PreventThrottling()
{
	bPreventThrottling = true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FBaseTimingTrack> SBaseTimingView::FindTrack(uint64 InTrackId)
{
	TSharedPtr<FBaseTimingTrack>* TrackPtrPtr = AllTracks.Find(InTrackId);
	return TrackPtrPtr ? *TrackPtrPtr : nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::EnumerateTracks(TFunctionRef<void(TSharedPtr<FBaseTimingTrack> Track)> Callback)
{
	for (auto& Entry : AllTracks)
	{
		Callback(Entry.Value);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TArray<Timing::ITimingViewExtender*> SBaseTimingView::GetExtenders() const
{
	return IModularFeatures::Get().GetModularFeatureImplementations<Timing::ITimingViewExtender>(Timing::TimingViewExtenderFeatureName);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ClearRelations()
{
	CurrentRelations.Empty();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindFirstEvent(bool bUseCustomFilter)
{
	INSIGHTS_SCOPED_LOG(FindFirstEvent);

	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}
	FindNextEvent(bUseCustomFilter);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindPrevEvent(bool bUseCustomFilter)
{
	INSIGHTS_SCOPED_LOG(FindPrevEvent);

	TSharedPtr<const ITimingEvent> BestMatchEvent;
	double StartTime = SelectedEvent.IsValid() ? SelectedEvent->GetStartTime() : std::numeric_limits<double>::max();

	TSharedPtr<FFilterConfigurator> Filter = bUseCustomFilter ? CustomFilterConfigurator : QuickFindVm->GetFilterConfigurator();

	auto EventFilter = [StartTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		return EventStartTime < StartTime;
	};

	FTimingEventSearchParameters Params(std::numeric_limits<double>::lowest(), StartTime, ETimingEventSearchFlags::StopAtFirstMatch, EventFilter);
	Params.FilterExecutor = Filter;
	Params.SearchDirection = FTimingEventSearchParameters::ESearchDirection::Backward;

	TSharedPtr<const FBaseTimingTrack> PriorityTrack = SelectedEvent.IsValid() ? SelectedEvent->GetTrack().ToSharedPtr() : nullptr;
	if (!PriorityTrack.IsValid() && Filter.IsValid())
	{
		PriorityTrack = FindPriorityTrack(*Filter->GetRootNode());
	}

	EnumerateFilteredTracks(Filter, PriorityTrack,
		[&Params, &BestMatchEvent]
		(TSharedPtr<const FBaseTimingTrack> Track)
		{
			Params.StartTime = BestMatchEvent.IsValid() ? BestMatchEvent->GetStartTime() : std::numeric_limits<double>::lowest();

			TSharedPtr<const ITimingEvent> FoundEvent = Track->SearchEvent(Params);
			if (FoundEvent.IsValid())
			{
				if (!BestMatchEvent.IsValid() || BestMatchEvent->GetStartTime() < FoundEvent->GetStartTime())
				{
					BestMatchEvent = FoundEvent;
				}
			}
		});

	PostFindEvent(BestMatchEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindNextEvent(bool bUseCustomFilter)
{
	INSIGHTS_SCOPED_LOG(FindNextEvent);

	TSharedPtr<const ITimingEvent> BestMatchEvent;
	double StartTime = SelectedEvent.IsValid() ? SelectedEvent->GetStartTime() : std::numeric_limits<double>::lowest();

	TSharedPtr<FFilterConfigurator> Filter = bUseCustomFilter ? CustomFilterConfigurator : QuickFindVm->GetFilterConfigurator();

	auto EventFilter = [StartTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		return EventStartTime > StartTime;
	};

	FTimingEventSearchParameters Params(StartTime, std::numeric_limits<double>::max(), ETimingEventSearchFlags::StopAtFirstMatch, EventFilter);
	Params.FilterExecutor = Filter;

	TSharedPtr<const FBaseTimingTrack> PriorityTrack = SelectedEvent.IsValid() ? SelectedEvent->GetTrack().ToSharedPtr() : nullptr;
	if (!PriorityTrack.IsValid() && Filter.IsValid())
	{
		PriorityTrack = FindPriorityTrack(*Filter->GetRootNode());
	}

	EnumerateFilteredTracks(Filter, PriorityTrack,
		[&Params, &BestMatchEvent]
		(TSharedPtr<const FBaseTimingTrack> Track)
		{
			Params.EndTime = BestMatchEvent.IsValid() ? BestMatchEvent->GetStartTime() : std::numeric_limits<double>::max();

			TSharedPtr<const ITimingEvent> FoundEvent = Track->SearchEvent(Params);
			if (FoundEvent.IsValid())
			{
				if (BestMatchEvent.IsValid())
				{
					ensure(FoundEvent->GetStartTime() < BestMatchEvent->GetStartTime());
				}
				BestMatchEvent = FoundEvent;
			}
		});

	PostFindEvent(BestMatchEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindLastEvent(bool bUseCustomFilter)
{
	INSIGHTS_SCOPED_LOG(FindLastEvent);

	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}
	FindPrevEvent(bUseCustomFilter);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindMaxEvent()
{
	INSIGHTS_SCOPED_LOG(FindMaxEvent);

	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}

	const double MaxValidTime = Viewport.GetMaxValidTime();
	TSharedPtr<const ITimingEvent> BestMatchEvent;
	double CurrentDuration = -1.0;

	TSharedPtr<FFilterConfigurator> Filter = QuickFindVm->GetFilterConfigurator();

	auto EventFilter = [&CurrentDuration, MaxValidTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		const double Duration = EventEndTime == std::numeric_limits<double>::infinity() ?
			MaxValidTime - EventStartTime : EventEndTime - EventStartTime;
		return Duration > CurrentDuration;
	};

	auto EventMatched = [&CurrentDuration, MaxValidTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		const double Duration = EventEndTime == std::numeric_limits<double>::infinity() ?
			MaxValidTime - EventStartTime : EventEndTime - EventStartTime;
		CurrentDuration = Duration;
	};

	FTimingEventSearchParameters Params(0.0, std::numeric_limits<double>::max(), ETimingEventSearchFlags::SearchAll, EventFilter, EventMatched);
	Params.FilterExecutor = Filter;

	TSharedPtr<const FBaseTimingTrack> PriorityTrack = SelectedEvent.IsValid() ? SelectedEvent->GetTrack().ToSharedPtr() : nullptr;
	if (!PriorityTrack.IsValid() && Filter.IsValid())
	{
		PriorityTrack = FindPriorityTrack(*Filter->GetRootNode());
	}

	EnumerateFilteredTracks(Filter, PriorityTrack,
		[&Params, &BestMatchEvent]
		(TSharedPtr<const FBaseTimingTrack> Track)
		{
			TSharedPtr<const ITimingEvent> FoundEvent = Track->SearchEvent(Params);
			if (FoundEvent.IsValid())
			{
				if (!BestMatchEvent.IsValid() || BestMatchEvent->GetDuration() < FoundEvent->GetDuration())
				{
					BestMatchEvent = FoundEvent;
				}
			}
		});

	PostFindEvent(BestMatchEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FindMinEvent()
{
	INSIGHTS_SCOPED_LOG(FindMinEvent);

	if (SelectedEvent.IsValid())
	{
		SelectedEvent.Reset();
		OnSelectedEventChangedDelegate.Broadcast(SelectedEvent);
	}

	const double MaxValidTime = Viewport.GetMaxValidTime();
	TSharedPtr<const ITimingEvent> BestMatchEvent;
	double CurrentDuration = std::numeric_limits<double>::max();

	TSharedPtr<FFilterConfigurator> Filter = QuickFindVm->GetFilterConfigurator();

	auto EventFilter = [&CurrentDuration, MaxValidTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		const double Duration = EventEndTime == std::numeric_limits<double>::infinity() ?
			MaxValidTime - EventStartTime : EventEndTime - EventStartTime;
		return Duration < CurrentDuration;
	};

	auto EventMatched = [&CurrentDuration, MaxValidTime](double EventStartTime, double EventEndTime, uint32 EventDepth)
	{
		const double Duration = EventEndTime == std::numeric_limits<double>::infinity() ?
			MaxValidTime - EventStartTime : EventEndTime - EventStartTime;
		CurrentDuration = Duration;
	};

	FTimingEventSearchParameters Params(0.0, std::numeric_limits<double>::max(), ETimingEventSearchFlags::SearchAll, EventFilter, EventMatched);
	Params.FilterExecutor = Filter;

	TSharedPtr<const FBaseTimingTrack> PriorityTrack = SelectedEvent.IsValid() ? SelectedEvent->GetTrack().ToSharedPtr() : nullptr;
	if (!PriorityTrack.IsValid() && Filter.IsValid())
	{
		PriorityTrack = FindPriorityTrack(*Filter->GetRootNode());
	}

	EnumerateFilteredTracks(Filter, PriorityTrack,
		[&Params, &BestMatchEvent]
		(TSharedPtr<const FBaseTimingTrack> Track)
		{
			TSharedPtr<const ITimingEvent> FoundEvent = Track->SearchEvent(Params);
			if (FoundEvent.IsValid())
			{
				if (!BestMatchEvent.IsValid() || BestMatchEvent->GetDuration() > FoundEvent->GetDuration())
				{
					BestMatchEvent = FoundEvent;
				}
			}
		});

	PostFindEvent(BestMatchEvent);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PostFindEvent(TSharedPtr<const ITimingEvent> BestMatchEvent)
{
	if (BestMatchEvent)
	{
		SelectedEvent = BestMatchEvent;
		bool bZoomOnFoundEvent = true;
		if (bZoomOnFoundEvent)
		{
			const double Duration = Viewport.RestrictDuration(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
			if (Duration > 0.0)
			{
				ZoomOnTimeInterval(SelectedEvent->GetStartTime() - Duration * 0.1, Duration * 1.2);
			}
		}
		BringIntoView(SelectedEvent->GetStartTime(), SelectedEvent->GetEndTime());
		TSharedPtr<FBaseTimingTrack> Track = ConstCastSharedPtr<FBaseTimingTrack>(SelectedEvent->GetTrack().ToSharedPtr());
		BringScrollableTrackIntoViewDelayed(Track, int32(SelectedEvent->GetDepth()));
		SelectTimingTrack(Track, true);
		OnSelectedTimingEventChanged();
	}
	else
	{
		const FName LogListingName = GetLogListingName();
		if (LogListingName != NAME_None)
		{
			FMessageLog ReportMessageLog(LogListingName);
			ReportMessageLog.Error(LOCTEXT("NoEventFound", "No event found!"));
			ReportMessageLog.Notify();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<const FBaseTimingTrack> SBaseTimingView::FindPriorityTrack(FFilterConfiguratorNode& Node)
{
	for (FBaseTreeNodePtr Child : Node.GetChildren())
	{
		check(Child.IsValid() && Child->Is<FFilterConfiguratorNode>());
		FFilterConfiguratorNode& ChildNode = Child->As<FFilterConfiguratorNode>();
		TSharedPtr<FFilter> Filter = ChildNode.GetSelectedFilter();
		if (Filter.IsValid())
		{
			if (TSharedPtr<const FBaseTimingTrack> Track = GetPriorityTrackForFilter(*Filter))
			{
				return Track;
			}
		}

		TSharedPtr<const FBaseTimingTrack> Result = FindPriorityTrack(ChildNode);
		if (Result.IsValid())
		{
			return Result;
		}
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::FilterAllTracks()
{
	LLM_SCOPE_BYTAG(Insights);

	FilterConfigurator = MakeShared<UE::Insights::FFilterConfigurator>(*QuickFindVm->GetFilterConfigurator());

	for (auto& Entry : AllTracks)
	{
		Entry.Value->SetFilterConfigurator(FilterConfigurator);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::ClearFilters()
{
	LLM_SCOPE_BYTAG(Insights);

	FilterConfigurator.Reset();

	for (auto& Entry : AllTracks)
	{
		Entry.Value->SetFilterConfigurator(nullptr);
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::PopulateTrackSuggestionList(const FString& Text, TArray<FString>& OutSuggestions)
{
	for (auto& Entry : AllTracks)
	{
		if (Text.IsEmpty() || Entry.Value->GetName().Contains(Text))
		{
			OutSuggestions.Add(Entry.Value->GetName());
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

class FBaseTimingTrackFilterContext : public FBaseFilterContext
{
public:
	static constexpr int32 TrackNameKey = static_cast<int32>(UE::Insights::EFilterField::TrackName);

public:
	FBaseTimingTrackFilterContext() = default;
	virtual ~FBaseTimingTrackFilterContext() = default;

	virtual bool GetDefaultReturnValue() const override
	{
		return true;
	}

	virtual bool HasData(int32 Key) const override
	{
		return Key == TrackNameKey;
	}

	virtual EFilterDataType GetDataType(int32 Key) const override
	{
		return Key == TrackNameKey ? EFilterDataType::String : EFilterDataType::Void;
	}

	virtual FStringView GetDataAsStringView(int32 Key) const override
	{
		return Track && Key == TrackNameKey ? Track->GetName() : FStringView();
	}
	virtual const TCHAR* GetDataAsCString(int32 Key) const override
	{
		return Track && Key == TrackNameKey ? *Track->GetName() : nullptr;
	}
	virtual const FString& GetDataAsString(int32 Key) const override
	{
		return Track && Key == TrackNameKey ? Track->GetName() : EmptyString;
	}

	void SetTrack(const FBaseTimingTrack* InTrack)
	{
		Track = InTrack;
	}

private:
	const FBaseTimingTrack* Track = nullptr;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::EnumerateFilteredTracks(TSharedPtr<UE::Insights::FFilterConfigurator> InFilterConfigurator, TSharedPtr<const FBaseTimingTrack> PriorityTrack, EnumerateFilteredTracksCallback Callback)
{
	FBaseTimingTrackFilterContext FilterContext;

	// Call the callback for the PriorityTrack first if it passes the filters.
	// This is an optimization because in many cases, the next/prev event will be on the same track
	// and searching this one first will potentially avoid searching all events on other tracks.
	uint64 SkipId = std::numeric_limits<uint64>::max();
	if (PriorityTrack.IsValid())
	{
		SkipId = PriorityTrack->GetId();
		if (PriorityTrack->IsVisible())
		{
			FilterContext.SetTrack(PriorityTrack.Get());
			if (InFilterConfigurator->ApplyFilters(FilterContext))
			{
				Callback(PriorityTrack);
			}
		}
	}

	for (auto& Entry : AllTracks)
	{
		if (Entry.Value->GetId() != SkipId && Entry.Value->IsVisible())
		{
			FilterContext.SetTrack(Entry.Value.Get());
			if (InFilterConfigurator->ApplyFilters(FilterContext))
			{
				Callback(Entry.Value);
			}
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::UpdateFilters()
{
	if (!bUpdateFilters)
	{
		return;
	}

	const TSharedPtr<const TraceServices::IAnalysisSession> Session = GetAnalysisSession();
	if (Session && Session->IsAnalysisComplete())
	{
		// This will be the final update.
		bUpdateFilters = false;
	}

	if (FilterConfigurator.IsValid())
	{
		FilterConfigurator->Update();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SBaseTimingView::FSettings SBaseTimingView::GetCurrentSettings() const
{
	FSettings Settings;
	Settings.bAutoHideEmptyTracks = IsAutoHideEmptyTracksEnabled();
	Settings.bAllowPanningOnScreenEdges = bAllowPanningOnScreenEdges;
	Settings.bSmoothZooming = bIsSmoothZoomingEnabled;
	Settings.bAutoScroll = bAutoScroll;
	Settings.AutoScrollFrameAlignment = AutoScrollFrameAlignment;
	Settings.AutoScrollViewportOffsetPercent = AutoScrollViewportOffsetPercent;
	Settings.AutoScrollMinDelay = AutoScrollMinDelay;
	return Settings;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

double SBaseTimingView::AlignAutoScrollStartTime(double DefaultStartTime) const
{
	if (OnAlignAutoScrollStartTimeDelegate.IsBound())
	{
		return OnAlignAutoScrollStartTimeDelegate.Execute(Viewport, AutoScrollFrameAlignment, AutoScrollViewportOffsetPercent, DefaultStartTime);
	}
	return DefaultStartTime;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<const TraceServices::IAnalysisSession> SBaseTimingView::GetAnalysisSession() const
{
	if (OnGetAnalysisSessionDelegate.IsBound())
	{
		return OnGetAnalysisSessionDelegate.Execute();
	}
	return nullptr;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool SBaseTimingView::IsDebugInfoEnabled() const
{
	if (OnIsDebugInfoEnabledDelegate.IsBound())
	{
		return OnIsDebugInfoEnabledDelegate.Execute();
	}
	return false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FName SBaseTimingView::GetLogListingName() const
{
	if (OnGetLogListingNameDelegate.IsBound())
	{
		return OnGetLogListingNameDelegate.Execute();
	}
	return NAME_None;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::LoadSettings(FSettings& OutSettings) const
{
	OnLoadSettingsDelegate.ExecuteIfBound(OutSettings);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SaveSetting(ESetting Setting, const FSettings& Settings)
{
	OnSaveSettingDelegate.ExecuteIfBound(Setting, Settings);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::LoadGoToTimeSettings(FGoToTimeSettings& OutSettings) const
{
	OnLoadGoToTimeSettingsDelegate.ExecuteIfBound(OutSettings);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SBaseTimingView::SaveGoToTimeSettings(const FGoToTimeSettings& Settings)
{
	OnSaveGoToTimeSettingsDelegate.ExecuteIfBound(Settings);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef INSIGHTS_SCOPED_LOG
#undef LOCTEXT_NAMESPACE
