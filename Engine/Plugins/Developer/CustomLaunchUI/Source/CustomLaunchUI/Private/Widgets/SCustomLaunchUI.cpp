// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SCustomLaunchUI.h"
#include "SlateOptMacros.h"
#include "Styling/StyleColors.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Profiles/SCustomLaunchProfilesPanel.h"
#include "Widgets/Output/SCustomLaunchLaunchPanel.h"
#include "ILauncher.h"


#define LOCTEXT_NAMESPACE "SCustomLaunchUI"


SCustomLaunchUI::SCustomLaunchUI()
{
}


SCustomLaunchUI::~SCustomLaunchUI()
{
	if (LauncherWorker.IsValid())
	{
		LauncherWorker->Cancel();
		FPlatformProcess::Sleep(0.5f);
	}
}


BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
void SCustomLaunchUI::Construct(const FArguments& InArgs, const TSharedRef<CustomLaunchUI::FModel>& InModel)
{
	Model = InModel;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(0)
		[
			SAssignNew(LauncherPanelWidgetSwitcher, SWidgetSwitcher)
			.WidgetIndex(Panel_Profiles)
		
			// Profiles panel
			+SWidgetSwitcher::Slot()
			[
				SAssignNew(ProfileSelectorPanel, SCustomLaunchProfilesPanel, Model.ToSharedRef())
				.OnProfileLaunchClicked(this, &SCustomLaunchUI::OnProfileRun)
			]

			// Progress Panel
			+SWidgetSwitcher::Slot()
			[
				SAssignNew(LaunchProgressPanel, SCustomLaunchLaunchPanel, Model.ToSharedRef())
				.OnCloseClicked(this, &SCustomLaunchUI::OnProgressClose)
				.OnRerunClicked(this, &SCustomLaunchUI::OnRerunClicked)
			]
		]
	];
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION


void SCustomLaunchUI::OnProfileRun(const ILauncherProfilePtr& Profile)
{
	LaunchProgressPanel->ClearLog();

	LauncherProfile = Profile;
	if (LauncherProfile.IsValid())
	{
		LauncherWorker = Model->GetLauncher()->Launch(Model->GetDeviceProxyManager(), LauncherProfile.ToSharedRef());
	
		if (LauncherWorker.IsValid())
		{
			LaunchProgressPanel->SetLauncherWorker(LauncherWorker.ToSharedRef());
			LauncherPanelWidgetSwitcher->SetActiveWidgetIndex(Panel_Progress);
		}
	}
}



FReply SCustomLaunchUI::OnProgressClose()
{
	if (LauncherWorker.IsValid())
	{
		LauncherWorker->Cancel();
	}
	LauncherProfile.Reset();

	LauncherPanelWidgetSwitcher->SetActiveWidgetIndex(Panel_Profiles);
	ProfileSelectorPanel->OnProfileLaunchComplete();

	return FReply::Handled();
}



FReply SCustomLaunchUI::OnRerunClicked()
{
	LaunchProgressPanel->ClearLog();

	if (LauncherWorker.IsValid())
	{
		LauncherWorker->Cancel();
	}
	LauncherWorker = Model->GetLauncher()->Launch(Model->GetDeviceProxyManager(), LauncherProfile.ToSharedRef());

	if (LauncherWorker.IsValid())
	{
		LaunchProgressPanel->SetLauncherWorker(LauncherWorker.ToSharedRef());
	}

	return FReply::Handled();
}



#undef LOCTEXT_NAMESPACE
