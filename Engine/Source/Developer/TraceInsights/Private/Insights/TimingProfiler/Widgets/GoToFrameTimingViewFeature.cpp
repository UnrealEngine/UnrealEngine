// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Insights/TimingProfiler/Widgets/GoToFrameTimingViewFeature.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"

// TraceInsightsCore
#include "InsightsCore/Timing/Widgets/SBaseTimingView.h"

// TraceInsights
#include "Insights/InsightsManager.h"
#include "Insights/InsightsSettings.h"
#include "Insights/InsightsStyle.h"
#include "Insights/TimingProfiler/TimingProfilerCommands.h"
#include "Insights/TimingProfiler/Widgets/SGoToFrameDialog.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::STimingView"

namespace UE::Insights::TimingProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

FGoToFrameTimingViewFeature::FGoToFrameTimingViewFeature(FOnShowFrameTrack InOnShowFrameTrack)
	: OnShowFrameTrack(MoveTemp(InOnShowFrameTrack))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToFrameTimingViewFeature::BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList)
{
	// The view has registered FBaseTimingViewCommands, the parent context, before any feature binds. Register() does
	// nothing if FTimingViewCommands is already registered.
	FTimingViewCommands::Register();

	InCommandList.MapAction(
		FTimingViewCommands::Get().GoToFrame,
		FExecuteAction::CreateSP(this, &FGoToFrameTimingViewFeature::GoToFrame_Execute, TWeakPtr<SBaseTimingView>(InView)));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToFrameTimingViewFeature::ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender)
{
	InExtender->AddMenuExtension("GoToTime", EExtensionHook::Before, nullptr, FMenuExtensionDelegate::CreateSP(this, &FGoToFrameTimingViewFeature::AddMenuEntry));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToFrameTimingViewFeature::AddMenuEntry(FMenuBuilder& MenuBuilder)
{
	const FTimingViewCommands& Commands = FTimingViewCommands::Get();

	MenuBuilder.AddMenuEntry(Commands.GoToFrame,
		FName("GoToFrame"),
		TAttribute<FText>(),
		TAttribute<FText>(),
		FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.FramesTrack"));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToFrameTimingViewFeature::GoToFrame_Execute(TWeakPtr<SBaseTimingView> InWeakView)
{
	const TSharedPtr<SBaseTimingView> View = InWeakView.Pin();
	if (!View.IsValid())
	{
		return;
	}

	// Spawn container window
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("GoToFrameTitle", "Go to Frame"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	// Retrieve saved preferences
	const FInsightsSettings& Settings = FInsightsManager::GetSettings();

	// Spawn window contents
	TSharedRef<SGoToFrameDialog> Dialog = SNew(SGoToFrameDialog)
		.ParentWindow(Window)
		.InitialFrameType(Settings.GetGoToFrameType())
		.InitialFrameNumber(Settings.GetGoToFrameFrameNumber())
		.InitialSelectTimeRange(Settings.IsGoToFrameSelectTimeRangeEnabled())
		.InitialZoomTimingView(Settings.IsGoToFrameZoomTimingViewEnabled())
		.OnGetAnalysisSession(View.ToSharedRef(), &SBaseTimingView::GetAnalysisSession)
		.OnNavigate_Lambda([ShowFrameTrack = OnShowFrameTrack, InWeakView](double StartTime, double EndTime, uint64 FrameNumber, bool bSelectTimeRange, bool bZoomTimingView, ETraceFrameType FrameType)
		{
			const TSharedPtr<SBaseTimingView> TimingView = InWeakView.Pin();
			if (!TimingView.IsValid())
			{
				return;
			}

			// Whenever navigate is called with valid parameters, save the values to disk
			FInsightsSettings& MutableSettings = FInsightsManager::GetSettings();
			MutableSettings.SetGoToFrameType(FrameType);
			MutableSettings.SetGoToFrameFrameNumber((int64)FrameNumber);
			MutableSettings.SetGoToFrameSelectTimeRange(bSelectTimeRange);
			MutableSettings.SetGoToFrameZoomTimingView(bZoomTimingView);
			MutableSettings.SaveToConfig();

			ShowFrameTrack.ExecuteIfBound(FrameType);

			// Disable auto-scroll; otherwise its next update scrolls the view back to the end of the session.
			TimingView->SetAutoScroll(false);

			// Zoom or center based on navigate parameters
			const double Duration = EndTime - StartTime;
			if (bZoomTimingView)
			{
				TimingView->ZoomOnTimeInterval(StartTime - Duration * 0.1, Duration * 1.2);
			}
			else
			{
				TimingView->CenterOnTimeInterval(StartTime, Duration);
			}

			if (bSelectTimeRange)
			{
				TimingView->SelectTimeInterval(StartTime, Duration);
			}
		});

	// Spawn the modal and focus the frame number input field. The modal will keep focus while opened.
	Window->SetContent(Dialog);
	Window->SetWidgetToFocusOnActivate(Dialog->GetFrameNumberBox());
	FSlateApplication::Get().AddModalWindow(Window, View);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::TimingProfiler

#undef LOCTEXT_NAMESPACE
