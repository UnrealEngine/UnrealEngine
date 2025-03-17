// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Widgets/SCompoundWidget.h"
#include "Model/CustomLaunchUIModel.h"
#include "ILauncherWorker.h"

class SWidgetSwitcher;
class SCustomLaunchLaunchPanel;
class SCustomLaunchProfilesPanel;

class SCustomLaunchUI : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SCustomLaunchUI) { }
	SLATE_END_ARGS()

public:
	SCustomLaunchUI();
	~SCustomLaunchUI();

public:
	void Construct(const FArguments& InArgs, const TSharedRef<CustomLaunchUI::FModel>& InModel);

private:
	void OnProfileRun(const ILauncherProfilePtr& Profile);
	FReply OnProgressClose();
	FReply OnRerunClicked();

	ILauncherWorkerPtr LauncherWorker;
	ILauncherProfilePtr LauncherProfile;
	TSharedPtr<CustomLaunchUI::FModel> Model;

	enum EPanel
	{
		Panel_Profiles = 0,
		Panel_Progress = 1,
	};

	TSharedPtr<SWidgetSwitcher> LauncherPanelWidgetSwitcher;
	TSharedPtr<SCustomLaunchProfilesPanel> ProfileSelectorPanel;
	TSharedPtr<SCustomLaunchLaunchPanel> LaunchProgressPanel;
};
