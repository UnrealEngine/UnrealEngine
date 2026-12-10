// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SObjectProfilerToolbar.h"

#include "Framework/MultiBox/MultiBoxExtender.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Modules/ModuleManager.h"
#include "ToolMenus.h"
#include "ToolMenuDelegates.h"
#include "Widgets/SBoxPanel.h"

// TraceInsights
#include "Insights/InsightsCommands.h"
#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/IUnrealInsightsModule.h"
#include "Insights/ObjectProfiler/ObjectProfilerCommands.h"
#include "Insights/ObjectProfiler/Widgets/SObjectProfilerWindow.h"

////////////////////////////////////////////////////////////////////////////////////////////////////

#define LOCTEXT_NAMESPACE "UE::Insights::ObjectProfiler"

namespace UE::Insights::ObjectProfiler
{

////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectProfilerToolbar::SObjectProfilerToolbar()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

SObjectProfilerToolbar::~SObjectProfilerToolbar()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectProfilerToolbar::AddPanelSelector(FToolMenuSection& Section, const FInsightsMajorTabConfig& Config)
{
	const FName MenuName("ObjectProfiler.MainToolBar.PanelSelectorMenu");
	UToolMenu* PanelsMenu = UToolMenus::Get()->RegisterMenu(MenuName, NAME_None, EMultiBoxType::Menu);
	if (PanelsMenu == nullptr)
	{
		return;
	}

	FToolMenuSection& PanelsSection = PanelsMenu->AddSection("InsightsTabs");
	if (Config.ShouldRegisterMinorTab(FObjectProfilerTabs::ObjectTableTreeViewId))
	{
		PanelsSection.AddMenuEntry(FObjectProfilerCommands::Get().ToggleObjectTableTreeViewVisibility, TAttribute<FText>(), TAttribute<FText>(), FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.ObjectTableTreeView"));
	}
	if (Config.ShouldRegisterMinorTab(FObjectProfilerTabs::ObjectDetailsViewId))
	{
		PanelsSection.AddMenuEntry(FObjectProfilerCommands::Get().ToggleObjectDetailsViewVisibility, TAttribute<FText>(), TAttribute<FText>(), FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.ObjectDetailsView"));
	}
	if (Config.ShouldRegisterMinorTab(FObjectProfilerTabs::SnapshotMetricsViewId))
	{
		PanelsSection.AddMenuEntry(FObjectProfilerCommands::Get().ToggleSnapshotMetricsViewVisibility, TAttribute<FText>(), TAttribute<FText>(), FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.ObjectDetailsView"));
	}

	Section.AddEntry(FToolMenuEntry::InitComboButton(
		"PanelSelector",
		FUIAction(),
		FNewToolMenuChoice(FNewToolMenuWidget::CreateLambda([MenuName](const FToolMenuContext& Context)
		{
			return UToolMenus::Get()->GenerateWidget(MenuName, Context);
		})),
		LOCTEXT("PanelsText", "Panels"),
		LOCTEXT("PanelsToolTip", "Open/Close the available panels."),
		FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.PanelMenu.Toolbar"),
		false));
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void SObjectProfilerToolbar::Construct(const FArguments& InArgs, const FInsightsMajorTabConfig& Config)
{
	const FName ToolBarName = FName("ObjectProfiler.MainToolBar");
	const FName RightSideToolBarName = FName("ObjectProfiler.RightToolBar");
	const UToolMenus* ToolMenus = UToolMenus::Get();

	{
		FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
		if (!ToolMenus->IsMenuRegistered(ToolBarName))
		{
			UToolMenu* MainToolBar = UToolMenus::Get()->RegisterMenu(ToolBarName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
			FToolMenuSection& MainSection = MainToolBar->AddSection(FName("Main"));
			AddPanelSelector(MainSection, Config);
		}
		if (!ToolMenus->IsMenuRegistered(RightSideToolBarName))
		{
			UToolMenu* RightSideToolBar = UToolMenus::Get()->RegisterMenu(RightSideToolBarName, NAME_None, EMultiBoxType::SlimHorizontalToolBar);
			RightSideToolBar->AddSection(FName("SnapshotInfo"));
		}
	}

	FToolMenuContext MenuContext(FInsightsManager::Get()->GetCommandList());

	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center)
		.FillWidth(1.0)
		.Padding(0.0f)
		[
			UToolMenus::Get()->GenerateWidget(ToolBarName, MenuContext)
		]

		+ SHorizontalBox::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.AutoWidth()
		.Padding(0.0f)
		[
			UToolMenus::Get()->GenerateWidget(RightSideToolBarName, MenuContext)
		]
	];
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler

#undef LOCTEXT_NAMESPACE
