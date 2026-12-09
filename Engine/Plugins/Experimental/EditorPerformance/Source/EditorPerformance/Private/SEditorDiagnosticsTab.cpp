// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SEditorDiagnosticsTab.h"

#include "CrashDiagnosticsModule.h"
#include "SEditorPerformanceDialogs.h"
#include "EditorSysConfigAssistantSubsystem.h"
#include "StallLogSubsystem.h"

#include "Editor/EditorEngine.h"
#include "Editor/EditorPerformanceSettings.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/StyleColors.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSplitter.h"

#define LOCTEXT_NAMESPACE "EditorDiagnostics"

extern UNREALED_API UEditorEngine* GEditor;

FEditorDiagnosticsCommands::FEditorDiagnosticsCommands()
	: TCommands<FEditorDiagnosticsCommands>(
		TEXT("EditorDiagnostics"),
		NSLOCTEXT("Contexts", "EditorDiagnostics", "Editor Diagnostics"),
		NAME_None, // Parent
		FAppStyle::GetAppStyleSetName() // Icon Style Set
	)
{
}

void FEditorDiagnosticsCommands::RegisterCommands()
{	
	UI_COMMAND(SetShowActivityMonitor, "Activity", "Displays the activity monitor", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SetShowStalls, "Stalls", "Displays the stalls log", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SetShowCrashes, "Crashes", "Displays the crashes log", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(SetShowSystemConfig, "System", "Displays the system config", EUserInterfaceActionType::ToggleButton, FInputChord());
}

void SEditorDiagnosticsTab::Construct(const FArguments& InArgs)
{
	SDockTab::Construct(InArgs);

	TSharedRef<SBorder> ContentBorderRef =
		SNew(SBorder)
		.Padding(0.f)
		.BorderImage(FAppStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FSlateColor(EStyleColor::Panel));

	ContentBorder = ContentBorderRef;

	TSharedRef<SWidget> Splitter
		= SNew(SBox)
		.Padding(2.f)
		[
			SNew(SSplitter)
			.Orientation(Orient_Horizontal)
			.PhysicalSplitterHandleSize(2.0f)
			+SSplitter::Slot()
			.SizeRule(SSplitter::SizeToContent)
			[
				SNew(SBorder)
				.Padding(0.f)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
				[
					SNew(SBox)
					.MinDesiredWidth(64.f)
					[
						CreateToolBar()
					]
				]
			]
			+SSplitter::Slot()
			.SizeRule(SSplitter::FractionOfParent)
			[
				ContentBorderRef
			]
		];

	SetContent(Splitter);
}

TSharedRef<SWidget> SEditorDiagnosticsTab::CreateToolBar()
{
	TSharedRef<FUICommandList> ToolBarCommandList = MakeShared<FUICommandList>();

	bool bIsActivityMonitorAvailable = false;

	UEditorPerformanceSettings* EditorPerformanceSettings = GetMutableDefault<UEditorPerformanceSettings>();
	if (EditorPerformanceSettings && EditorPerformanceSettings->bEnableEditorPeformanceTool)
	{
		bIsActivityMonitorAvailable = true;

		TWeakPtr<FUICommandInfo> ShowActivityMonitorCommand = FEditorDiagnosticsCommands::Get().SetShowActivityMonitor;

		ToolBarCommandList->MapAction(FEditorDiagnosticsCommands::Get().SetShowActivityMonitor,
			FExecuteAction::CreateRaw(this, &SEditorDiagnosticsTab::SetShowActivityMonitor),
			FCanExecuteAction(),
			FGetActionCheckState::CreateLambda([this, ShowActivityMonitorCommand] ()
				{
					return SelectedCommand == ShowActivityMonitorCommand ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;		
				}));
	}

	TWeakPtr<FUICommandInfo> ShowStallsCommand = FEditorDiagnosticsCommands::Get().SetShowStalls;
	ToolBarCommandList->MapAction(FEditorDiagnosticsCommands::Get().SetShowStalls,
		FExecuteAction::CreateRaw(this, &SEditorDiagnosticsTab::SetShowStalls),
		FCanExecuteAction(),
		FGetActionCheckState::CreateLambda([this, ShowStallsCommand] ()
			{
				return SelectedCommand == ShowStallsCommand ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;		
			}));

	TWeakPtr<FUICommandInfo> ShowCrashesCommand = FEditorDiagnosticsCommands::Get().SetShowCrashes;
	ToolBarCommandList->MapAction(FEditorDiagnosticsCommands::Get().SetShowCrashes,
		FExecuteAction::CreateRaw(this, &SEditorDiagnosticsTab::SetShowCrashes),
		FCanExecuteAction(),
		FGetActionCheckState::CreateLambda([this, ShowCrashesCommand] ()
			{
				return SelectedCommand == ShowCrashesCommand ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			}));

	// System Config
	bool bIsSystemConfigAvailable = false;
	if (UEditorSysConfigAssistantSubsystem* SysConfigSubsystem = GEditor->GetEditorSubsystem<UEditorSysConfigAssistantSubsystem>())
	{
		bIsSystemConfigAvailable = true;

		TWeakPtr<FUICommandInfo> ShowSystemConfigCommand = FEditorDiagnosticsCommands::Get().SetShowSystemConfig;

		ToolBarCommandList->MapAction(FEditorDiagnosticsCommands::Get().SetShowSystemConfig,
			FExecuteAction::CreateRaw(this, &SEditorDiagnosticsTab::SetShowSystemConfig),
			FCanExecuteAction(),
			FGetActionCheckState::CreateLambda([this, ShowSystemConfigCommand] ()
				{
					return SelectedCommand == ShowSystemConfigCommand ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				}));
	}

	constexpr bool bForceSmallIcons = true; 
	ToolBarBuilder = MakeShared<FVerticalToolBarBuilder>(ToolBarCommandList, FMultiBoxCustomization::None, TSharedPtr<FExtender>(), bForceSmallIcons);
	ToolBarBuilder->SetLabelVisibility(EVisibility::Visible);

	ToolBarBuilder->SetStyle(&FAppStyle::Get(), "CategoryDrivenContentBuilderToolbarWithLabels");

	ToolBarCommands.Reset();
	auto AddButton = [this](const TSharedPtr<FUICommandInfo>& Command)
	{
		ToolBarBuilder->AddToolBarButton(Command);
		ToolBarCommands.Add(Command);
	};

	if (bIsActivityMonitorAvailable)
	{
		AddButton(FEditorDiagnosticsCommands::Get().SetShowActivityMonitor);
	}
	AddButton(FEditorDiagnosticsCommands::Get().SetShowStalls);
	AddButton(FEditorDiagnosticsCommands::Get().SetShowCrashes);
	if (bIsSystemConfigAvailable)
	{
		AddButton(FEditorDiagnosticsCommands::Get().SetShowSystemConfig);
	}

	TSharedRef<SWidget> ToolBarWidget = ToolBarBuilder->MakeWidget();

	if (bIsActivityMonitorAvailable)
	{
		SetShowActivityMonitor();
	}
	else
	{
		SetShowStalls();
	}

	return ToolBarWidget;
}

void SEditorDiagnosticsTab::UpdateSelectedToolBarIndex()
{
	if (ToolBarBuilder.IsValid())
	{
		ToolBarBuilder->SetLastSelectedCommandIndex(ToolBarCommands.IndexOfByKey(SelectedCommand));
	}
}

TSharedRef<SWidget> SEditorDiagnosticsTab::CreateActivityMonitorPanel()
{
	return SNew(SEditorPerformanceReportDialog);
}

TSharedRef<SWidget> SEditorDiagnosticsTab::CreateStallLogPanel()
{
	UStallLogSubsystem* StallLogSubsystem = GEditor->GetEditorSubsystem<UStallLogSubsystem>();

	return StallLogSubsystem->CreateStallLogPanel();
}

TSharedRef<SWidget> SEditorDiagnosticsTab::CreateCrashesLogPanel()
{
	using namespace UE::Editor::CrashDiagnostics;
	FCrashDiagnosticsModule& CrashDiagnostics = FCrashDiagnosticsModule::GetChecked();
	return CrashDiagnostics.CreateCrashLogPanel();
}

TSharedRef<SWidget> SEditorDiagnosticsTab::CreateSystemConfigPanel()
{
	UEditorSysConfigAssistantSubsystem* SysConfigAssistantSubsystem = GEditor->GetEditorSubsystem<UEditorSysConfigAssistantSubsystem>();
	if (!IsValid(SysConfigAssistantSubsystem))
	{
		// The subsystem is absent in a cooked editor, unattended script, or Slate commandlet, so show an empty panel.
		return SNullWidget::NullWidget;
	}
	return SysConfigAssistantSubsystem->CreateSystemConfigPanel();
}

void SEditorDiagnosticsTab::SetShowActivityMonitor()
{
	if (TSharedPtr<SBorder> BorderWidget = ContentBorder.Pin())
	{
		BorderWidget->SetContent(CreateActivityMonitorPanel());
		SelectedCommand = FEditorDiagnosticsCommands::Get().SetShowActivityMonitor;
		UpdateSelectedToolBarIndex();
	}
}

void SEditorDiagnosticsTab::SetShowStalls()
{
	if (TSharedPtr<SBorder> BorderWidget = ContentBorder.Pin())
	{
		BorderWidget->SetContent(CreateStallLogPanel());
		SelectedCommand = FEditorDiagnosticsCommands::Get().SetShowStalls;
		UpdateSelectedToolBarIndex();
	}
}

void SEditorDiagnosticsTab::SetShowCrashes()
{
	if (TSharedPtr<SBorder> BorderWidget = ContentBorder.Pin())
	{
		BorderWidget->SetContent(CreateCrashesLogPanel());
		SelectedCommand = FEditorDiagnosticsCommands::Get().SetShowCrashes;
		UpdateSelectedToolBarIndex();
	}
}

void SEditorDiagnosticsTab::SetShowSystemConfig()
{
	if (TSharedPtr<SBorder> BorderWidget = ContentBorder.Pin())
	{
		BorderWidget->SetContent(CreateSystemConfigPanel());
		SelectedCommand = FEditorDiagnosticsCommands::Get().SetShowSystemConfig;
		UpdateSelectedToolBarIndex();
	}
}

void SEditorDiagnosticsTab::ShowPage(EEditorDiagnosticsPage Page)
{
	switch (Page)
	{
	case EEditorDiagnosticsPage::ActivityMonitor:
		SetShowActivityMonitor();
		break;
	case EEditorDiagnosticsPage::Stalls:
		SetShowStalls();
		break;
	case EEditorDiagnosticsPage::Crashes:
		SetShowCrashes();
		break;
	case EEditorDiagnosticsPage::SystemConfig:
		SetShowSystemConfig();
		break;
	}
}

#undef LOCTEXT_NAMESPACE
