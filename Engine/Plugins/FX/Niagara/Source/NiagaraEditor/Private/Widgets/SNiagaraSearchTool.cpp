// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SNiagaraSearchTool.h"

#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNiagaraFindInNiagara.h"
#include "Widgets/SNiagaraFindAndReplaceMaterialBinding.h"
#include "Widgets/Text/STextBlock.h"
#include "WorkspaceMenuStructure.h"
#include "WorkspaceMenuStructureModule.h"

#define LOCTEXT_NAMESPACE "SNiagaraSearchTool"

const FName SNiagaraSearchTool::TabName(TEXT("NiagaraSearchTool"));

void SNiagaraSearchTool::Construct(const FArguments& InArgs)
{
	ChildSlot
	[
		SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(4.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.0f, 0.0f, 0.0f, 4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox")
					.IsChecked_Lambda([this]{ return GetPanelToggleState(0); })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState s){ OnPanelToggleChanged(s, 0); })
					[
						SNew(STextBlock).Margin(FMargin(8.0f, 4.0f)).Text(LOCTEXT("TabFind", "Graph Search"))
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SCheckBox).Style(FAppStyle::Get(), "ToggleButtonCheckbox")
					.IsChecked_Lambda([this]{ return GetPanelToggleState(1); })
					.OnCheckStateChanged_Lambda([this](ECheckBoxState s){ OnPanelToggleChanged(s, 1); })
					[
						SNew(STextBlock).Margin(FMargin(8.0f, 4.0f)).Text(LOCTEXT("TabBindings", "Material Bindings"))
					]
				]
			]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SAssignNew(Switcher, SWidgetSwitcher).WidgetIndex(0)
				+ SWidgetSwitcher::Slot() [ SNew(SNiagaraFindInNiagara) ]
				+ SWidgetSwitcher::Slot() [ SNew(SNiagaraFindAndReplaceMaterialBinding) ]
			]
		]
	];
}

void SNiagaraSearchTool::SetActivePanel(int32 NewIndex)
{
	ActivePanelIndex = NewIndex;
	if (Switcher.IsValid()) { Switcher->SetActiveWidgetIndex(NewIndex); }
}

ECheckBoxState SNiagaraSearchTool::GetPanelToggleState(int32 PanelIndex) const
{
	return ActivePanelIndex == PanelIndex ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SNiagaraSearchTool::OnPanelToggleChanged(ECheckBoxState NewState, int32 PanelIndex)
{
	// Treat as a radio group — re-checking the active tab is a no-op; clicking the inactive tab activates it.
	if (NewState == ECheckBoxState::Checked && ActivePanelIndex != PanelIndex)
	{
		SetActivePanel(PanelIndex);
	}
}

void SNiagaraSearchTool::RegisterTabSpawner()
{
	FGlobalTabmanager::Get()->RegisterNomadTabSpawner(SNiagaraSearchTool::TabName,
		FOnSpawnTab::CreateStatic(&SNiagaraSearchTool::SpawnTab))
		.SetDisplayName(LOCTEXT("TabDisplayName", "Find in Niagara"))
		.SetTooltipText(LOCTEXT("TabTooltip", "Audit Niagara material-parameter bindings and search Niagara graphs project-wide."))
		.SetGroup(WorkspaceMenu::GetMenuStructure().GetFindCategory())
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"));
}

void SNiagaraSearchTool::UnregisterTabSpawner()
{
	if (FSlateApplication::IsInitialized())
	{
		FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(SNiagaraSearchTool::TabName);
	}
}

TSharedRef<SDockTab> SNiagaraSearchTool::SpawnTab(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).TabRole(ETabRole::NomadTab) [ SNew(SNiagaraSearchTool) ];
}

#undef LOCTEXT_NAMESPACE
