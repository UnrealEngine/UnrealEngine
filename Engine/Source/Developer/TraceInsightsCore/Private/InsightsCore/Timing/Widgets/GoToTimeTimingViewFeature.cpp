// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InsightsCore/Timing/Widgets/GoToTimeTimingViewFeature.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"

// TraceInsightsCore
#include "InsightsCore/Common/InsightsCoreStyle.h"
#include "InsightsCore/Timing/Widgets/BaseTimingViewCommands.h"
#include "InsightsCore/Timing/Widgets/SGoToTimeDialog.h"

#define LOCTEXT_NAMESPACE "UE::Insights::TimingProfiler::STimingView"

namespace UE::Insights
{

////////////////////////////////////////////////////////////////////////////////////////////////////

FGoToTimeTimingViewFeature::FGoToTimeTimingViewFeature(SBaseTimingView::FOnLoadGoToTimeSettings InOnLoadSettings, SBaseTimingView::FOnSaveGoToTimeSettings InOnSaveSettings)
	: OnLoadSettings(MoveTemp(InOnLoadSettings))
	, OnSaveSettings(MoveTemp(InOnSaveSettings))
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToTimeTimingViewFeature::BindCommands(const TSharedRef<SBaseTimingView>& InView, FUICommandList& InCommandList)
{
	InCommandList.MapAction(
		FBaseTimingViewCommands::Get().GoToTime,
		FExecuteAction::CreateSP(this, &FGoToTimeTimingViewFeature::GoToTime_Execute, TWeakPtr<SBaseTimingView>(InView)));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToTimeTimingViewFeature::ExtendContextMenu(const TSharedRef<SBaseTimingView>& InView, TSharedRef<FExtender> InExtender)
{
	InExtender->AddMenuExtension("QuickFind", EExtensionHook::After, nullptr, FMenuExtensionDelegate::CreateSP(this, &FGoToTimeTimingViewFeature::AddMenuEntry));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToTimeTimingViewFeature::AddMenuEntry(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.AddMenuEntry(FBaseTimingViewCommands::Get().GoToTime,
		FName("GoToTime"),
		TAttribute<FText>(),
		TAttribute<FText>(),
		FSlateIcon(FInsightsCoreStyle::GetStyleSetName(), "Icons.TimersView"));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FGoToTimeTimingViewFeature::GoToTime_Execute(TWeakPtr<SBaseTimingView> InWeakView)
{
	const TSharedPtr<SBaseTimingView> View = InWeakView.Pin();
	if (!View.IsValid())
	{
		return;
	}

	// Spawn container window
	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("GoToTimeTitle", "Go to Time"))
		.SizingRule(ESizingRule::Autosized)
		.SupportsMaximize(false)
		.SupportsMinimize(false);

	// Retrieve saved preferences
	SBaseTimingView::FGoToTimeSettings Settings;
	OnLoadSettings.ExecuteIfBound(Settings);

	// Spawn window contents
	TSharedRef<SGoToTimeDialog> Dialog = SNew(SGoToTimeDialog)
		.ParentWindow(Window)
		.InitialTime(Settings.Time)
		.InitialSelectTimeRange(Settings.bSelectTimeRange)
		.InitialZoomTimingView(Settings.bZoomTimingView)
		.InitialTimeRangeDuration(Settings.TimeRangeDuration)
		.OnNavigate_Lambda([SaveSettings = OnSaveSettings, InWeakView](double TargetTime, bool bSelectTimeRange, bool bZoomTimingView, double TimeRangeDuration)
		{
			const TSharedPtr<SBaseTimingView> TimingView = InWeakView.Pin();
			if (!TimingView.IsValid())
			{
				return;
			}

			// Whenever navigate is called with valid parameters, save the values
			SBaseTimingView::FGoToTimeSettings NewSettings;
			NewSettings.Time = TargetTime;
			NewSettings.bSelectTimeRange = bSelectTimeRange;
			NewSettings.bZoomTimingView = bZoomTimingView;
			NewSettings.TimeRangeDuration = TimeRangeDuration;
			SaveSettings.ExecuteIfBound(NewSettings);

			// Disable auto-scroll; otherwise its next update scrolls the view back to the end of the session.
			TimingView->SetAutoScroll(false);

			// TargetTime is the start of the interval
			if (bSelectTimeRange)
			{
				TimingView->SelectTimeInterval(TargetTime, TimeRangeDuration);
			}

			if (bZoomTimingView)
			{
				TimingView->ZoomOnTimeInterval(TargetTime - TimeRangeDuration * 0.1, TimeRangeDuration * 1.2);
			}
			else
			{
				TimingView->CenterOnTimeInterval(TargetTime, 0.0);
			}
		});

	// Spawn the modal and focus the timestamp input field. The modal will keep focus while opened.
	Window->SetContent(Dialog);
	Window->SetWidgetToFocusOnActivate(Dialog->GetTimeBox());
	FSlateApplication::Get().AddModalWindow(Window, View);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights

#undef LOCTEXT_NAMESPACE
