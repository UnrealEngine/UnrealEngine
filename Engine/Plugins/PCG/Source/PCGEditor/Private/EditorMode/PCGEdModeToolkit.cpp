// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/PCGEdModeToolkit.h"

#include "EditorMode/PCGEdModeCommands.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/Tools/PCGInteractiveTool.h"

#include "EditorModeManager.h"
#include "LevelEditorViewport.h"
#include "PropertyEditorModule.h"
#include "Toolkits/AssetEditorModeUILayer.h"
#include "Toolkits/BaseToolkit.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Tools/UEdMode.h"

#include "SPrimaryButton.h"
#include "Widgets/Input/STextComboBox.h"

#define LOCTEXT_NAMESPACE "PCGEditorModeToolkit"

void FPCGEditorModeToolkit::Init(const TSharedPtr<IToolkitHost>& InitToolkitHost, const TWeakObjectPtr<UEdMode> OwningMode)
{
	// @todo_pcg: To be removed with UI overhaul (shared with Modeling Tools) in the future
	bUsesToolkitBuilder = true;

	FModeToolkit::Init(InitToolkitHost, OwningMode);

	RegisterToolkitCallbacks();

	RegisterPalettes();

	CreateWidgets();

	ClearToolNotification();
	ClearToolWarning();

	SAssignNew(ToolkitWidget, SBorder)
	.HAlign(HAlign_Fill)
	.Padding(0)
	.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
	[
		ToolkitBuilder->GenerateWidget()->AsShared()
	];

	ShowModeWarnings();
}

FName FPCGEditorModeToolkit::GetToolkitFName() const
{
	return FName("PCGEditorMode");
}

FText FPCGEditorModeToolkit::GetBaseToolkitName() const
{
	return LOCTEXT("DisplayName", "PCGEditorMode Tool");
}

void FPCGEditorModeToolkit::GetToolPaletteNames(TArray<FName>& PaletteNames) const
{
	PaletteNames.Emplace("PCG Toolkit");
}

FText FPCGEditorModeToolkit::GetToolPaletteDisplayName(const FName PaletteName) const
{
	return FText::FromName(PaletteName);
}

void FPCGEditorModeToolkit::OnToolPaletteChanged(const FName PaletteName)
{
	// There is currently only one palette
	ensure(false);
}

FText FPCGEditorModeToolkit::GetActiveToolDisplayName() const
{
	return CachedActiveToolInfo.ToolDisplayName;
}

FText FPCGEditorModeToolkit::GetActiveToolMessage() const
{
	return CachedActiveToolInfo.ToolDisplayMessage;
}

void FPCGEditorModeToolkit::OnToolStarted(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	UpdateActiveTool();

	if (IsHosted())
	{
		GetToolkitHost()->AddViewportOverlayWidget(AcceptToolWidget.ToSharedRef());
		// Force a refresh of the tool widget with the new tool properties.
		AcceptToolWidget->Invalidate(EInvalidateWidgetReason::Volatility);
	}
}

void FPCGEditorModeToolkit::OnToolEnded(UInteractiveToolManager* Manager, UInteractiveTool* Tool)
{
	if (IsHosted())
	{
		GetToolkitHost()->RemoveViewportOverlayWidget(AcceptToolWidget.ToSharedRef());
	}

	ModeDetailsView->SetObject(nullptr);

	ToolkitBuilder->SetActiveToolDisplayName(FText::GetEmpty());
	ToolkitBuilder->SetActivePaletteCommandsVisibility(EVisibility::Visible);

	ClearToolNotification();
	ClearToolWarning();

	if (UPCGInteractiveTool* CurrentTool = CastChecked<UPCGInteractiveTool>(GetScriptableEditorMode()->GetToolManager(EToolsContextScope::EdMode)->GetActiveTool(EToolSide::Left), ECastCheckedType::NullAllowed))
	{
		UnregisterToolCallbacks(CurrentTool);
	}
}

void FPCGEditorModeToolkit::PostToolNotification(const FText& Message)
{
	ClearToolNotification();

	UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>();
	const TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();
	if (StatusBarSubsystem && ModeUILayerPtr)
	{
		ActiveToolMessageHandle = StatusBarSubsystem->PushStatusBarMessage(ModeUILayerPtr->GetStatusBarName(), Message);
	}
}

void FPCGEditorModeToolkit::ClearToolNotification()
{
	UStatusBarSubsystem* StatusBarSubsystem = GEditor->GetEditorSubsystem<UStatusBarSubsystem>();
	const TSharedPtr<FAssetEditorModeUILayer> ModeUILayerPtr = ModeUILayer.Pin();
	if (StatusBarSubsystem && ModeUILayerPtr)
	{
		StatusBarSubsystem->PopStatusBarMessage(ModeUILayerPtr->GetStatusBarName(), ActiveToolMessageHandle);
	}

	ActiveToolMessageHandle.Reset();
}

void FPCGEditorModeToolkit::PostToolWarning(const FText& Message)
{
	check(ToolkitSections && ToolkitSections->ToolWarningArea);
	ToolkitSections->ToolWarningArea->SetText(Message);
	ToolkitSections->ToolWarningArea->SetVisibility(EVisibility::Visible);
}

void FPCGEditorModeToolkit::ClearToolWarning()
{
	check(ToolkitSections && ToolkitSections->ToolWarningArea);
	ToolkitSections->ToolWarningArea->SetText(FText());
	ToolkitSections->ToolWarningArea->SetVisibility(EVisibility::Collapsed);
}

void FPCGEditorModeToolkit::ShowModeWarnings()
{
	FText WarningText{};
	if (GEditor->bIsSimulatingInEditor)
	{
		WarningText = LOCTEXT("SimulatingWarning", "Cannot use PCG Editor Mode while simulating.");
	}
	else if (GEditor->PlayWorld != nullptr)
	{
		WarningText = LOCTEXT("PIEWarning", "Cannot use PCG Editor Mode in PIE.");
	}

	if (!WarningText.IdenticalTo(ActiveWarning))
	{
		ActiveWarning = WarningText;
		ToolkitSections->ModeWarningArea->SetVisibility(ActiveWarning.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible);
		ToolkitSections->ModeWarningArea->SetText(ActiveWarning);
	}
}

void FPCGEditorModeToolkit::OnActiveViewportChanged(TSharedPtr<IAssetViewport> OldViewport, TSharedPtr<IAssetViewport> NewViewport) const
{
	// @todo_pcg: Needs to be confirmed in the long run once the toolkit is fleshed out. For now, just cancel the tool.
	if (ToolkitBuilder->HasActivePalette())
	{
		GetScriptableEditorMode()->GetInteractiveToolsContext()->EndTool(EToolShutdownType::Cancel);
	}
}

const FSlateBrush* FPCGEditorModeToolkit::GetActiveToolIcon() const
{
	return CachedActiveToolInfo.ToolIcon;
}

bool FPCGEditorModeToolkit::IsAcceptButtonEnabled() const
{
	return GetScriptableEditorMode()->GetInteractiveToolsContext()->CanAcceptActiveTool();
}

bool FPCGEditorModeToolkit::IsCancelButtonEnabled() const
{
	return GetScriptableEditorMode()->GetInteractiveToolsContext()->CanCancelActiveTool();
}

EVisibility FPCGEditorModeToolkit::GetAcceptButtonVisibility() const
{
	return GetScriptableEditorMode()->GetInteractiveToolsContext()->ActiveToolHasAccept() ? EVisibility::Visible : EVisibility::Collapsed;
}

EVisibility FPCGEditorModeToolkit::GetCancelButtonVisibility() const
{
	return GetScriptableEditorMode()->GetInteractiveToolsContext()->ActiveToolHasAccept() ? EVisibility::Visible : EVisibility::Collapsed;
}

FReply FPCGEditorModeToolkit::OnAcceptButtonClicked() const
{
	GetScriptableEditorMode()->GetInteractiveToolsContext()->EndTool(EToolShutdownType::Accept);
	return FReply::Handled();
}

FReply FPCGEditorModeToolkit::OnCancelButtonClicked() const
{
	GetScriptableEditorMode()->GetInteractiveToolsContext()->EndTool(EToolShutdownType::Cancel);
	return FReply::Unhandled();
}

void FPCGEditorModeToolkit::RegisterToolkitCallbacks()
{
	// Subscribe to receive settings change updates.
	UPCGEditorModeSettings* PCGEditorModeSettings = GetMutableDefault<UPCGEditorModeSettings>();
	PCGEditorModeSettings->OnSettingChanged().AddSP(SharedThis(this), &FPCGEditorModeToolkit::OnEditorModeSettingsChanged);

	GetScriptableEditorMode()->GetInteractiveToolsContext(EToolsContextScope::EdMode)->OnToolNotificationMessage.AddSP(this, &FPCGEditorModeToolkit::PostToolNotification);
	GetScriptableEditorMode()->GetInteractiveToolsContext(EToolsContextScope::EdMode)->OnToolWarningMessage.AddSP(this, &FPCGEditorModeToolkit::PostToolWarning);

	GetToolkitHost()->OnActiveViewportChanged().AddSP(this, &FPCGEditorModeToolkit::OnActiveViewportChanged);

	
}

void FPCGEditorModeToolkit::UnregisterToolkitCallbacks()
{
	GetToolkitHost()->OnActiveViewportChanged().RemoveAll(this);

	GetScriptableEditorMode()->GetInteractiveToolsContext(EToolsContextScope::EdMode)->OnToolNotificationMessage.RemoveAll(this);
	GetScriptableEditorMode()->GetInteractiveToolsContext(EToolsContextScope::EdMode)->OnToolWarningMessage.RemoveAll(this);

	UPCGEditorModeSettings* PCGEditorModeSettings = GetMutableDefault<UPCGEditorModeSettings>();
	PCGEditorModeSettings->OnSettingChanged().RemoveAll(this);
}

void FPCGEditorModeToolkit::RegisterToolCallbacks(UPCGInteractiveTool* CurrentTool)
{
	if (CurrentTool)
	{
		CurrentTool->OnPropertySetsModified.AddSP(this, &FPCGEditorModeToolkit::UpdateActiveTool);
		CurrentTool->OnPropertyModifiedDirectlyByTool.AddSP(this, &FPCGEditorModeToolkit::InvalidateCachedDetailPanelState);
		CurrentTool->OnToolWarningChanged.AddSP(this, &FPCGEditorModeToolkit::PostToolWarning);
	}
}

void FPCGEditorModeToolkit::UnregisterToolCallbacks(UPCGInteractiveTool* CurrentTool) const
{
	if (CurrentTool)
	{
		CurrentTool->OnPropertySetsModified.RemoveAll(this);
		CurrentTool->OnPropertyModifiedDirectlyByTool.RemoveAll(this);
		CurrentTool->OnToolWarningChanged.RemoveAll(this);
	}
}

void FPCGEditorModeToolkit::OnEditorModeSettingsChanged(UObject* InObject, FPropertyChangedEvent& InChangedEvent)
{
	// @todo_pcg: A safety precaution, but this may not be needed.
	if (InChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(UPCGEditorModeSettings, bEnableEditorMode))
	{
		GetScriptableEditorMode()->GetToolManager(EToolsContextScope::EdMode)->DeactivateTool(EToolSide::Left, EToolShutdownType::Cancel);
	}
}

void FPCGEditorModeToolkit::UpdateActiveTool()
{
	UInteractiveTool* CurrentTool = GetScriptableEditorMode()->GetToolManager(EToolsContextScope::EdMode)->GetActiveTool(EToolSide::Left);
	if (UPCGInteractiveTool* CurrentPCGTool = CastChecked<UPCGInteractiveTool>(CurrentTool, ECastCheckedType::NullAllowed))
	{
		CachedActiveToolInfo = CurrentPCGTool->GetToolInfo();

		ToolkitBuilder->SetActiveToolDisplayName(CachedActiveToolInfo.ToolDisplayName);

		if (const UPCGEditorModeSettings* Settings = GetDefault<UPCGEditorModeSettings>())
		{
			if (Settings->bHideToolButtonsDuringActiveTool)
			{
				ToolkitBuilder->SetActivePaletteCommandsVisibility(EVisibility::Collapsed);
			}
		}

		// Before actually changing the detail panel, we need to see where the current keyboard focus is, because
		// if it's inside the detail panel, we'll need to reset it to the detail panel as a whole, else we might
		// lose it entirely when that detail panel element gets destroyed (which would make us unable to receive any
		// hotkey presses until the user clicks somewhere).
		const TSharedPtr<SWidget> FocusedWidget = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (FocusedWidget != ModeDetailsView)
		{
			// Search upward from the currently focused widget
			TSharedPtr<SWidget> CurrentWidget = FocusedWidget;
			while (CurrentWidget.IsValid())
			{
				if (CurrentWidget == ModeDetailsView)
				{
					// Reset focus to the detail panel as a whole to avoid losing it when the inner elements change.
					FSlateApplication::Get().SetKeyboardFocus(ModeDetailsView);
					break;
				}

				CurrentWidget = CurrentWidget->GetParentWidget();
			}
		}

		ModeDetailsView->SetObjects({CurrentPCGTool->GetToolProperties(true)});
		RegisterToolCallbacks(CurrentPCGTool);
	}

	// @todo_pcg: If a tool property needs to invalidate the cached details panel, do it here. 
	// InvalidateCachedDetailPanelState(nullptr);
}

void FPCGEditorModeToolkit::InvalidateCachedDetailPanelState(UObject* ChangedObject) const
{
	ModeDetailsView->InvalidateCachedState();
}

void FPCGEditorModeToolkit::RegisterPalettes()
{
	const FPCGEditorModePaletteCommands& PaletteCommands = FPCGEditorModePaletteCommands::Get();
	const FPCGEditorModeToolCommands& ToolCommands = FPCGEditorModeToolCommands::Get();

	ToolkitSections = MakeShared<FToolkitSections>();
	ToolkitSections->DetailsView = ModeDetailsView;

	FToolkitBuilderArgs ToolkitBuilderArgs(GetScriptableEditorMode()->GetModeInfo().ToolbarCustomizationName);
	ToolkitBuilderArgs.ToolkitCommandList = GetToolkitCommands();
	ToolkitBuilderArgs.ToolkitSections = ToolkitSections;
	ToolkitBuilderArgs.SelectedCategoryTitleVisibility = EVisibility::Collapsed;

	ToolkitBuilder = MakeShared<FToolkitBuilder>(ToolkitBuilderArgs);

	const TSharedPtr<FToolPalette> LineToolPalette = MakeShared<FToolPalette>(PaletteCommands.LoadLineContextPalette, ToolCommands.GetLineContextToolCommands());
	ToolkitBuilder->AddPalette(std::move(LineToolPalette));

	const TSharedPtr<FToolPalette> PaintToolPalette = MakeShared<FToolPalette>(PaletteCommands.LoadPaintContextPalette, ToolCommands.GetPaintContextToolCommands());
	ToolkitBuilder->AddPalette(std::move(PaintToolPalette));

	const TSharedPtr<FToolPalette> VolumeToolPalette = MakeShared<FToolPalette>(PaletteCommands.LoadVolumeContextPalette, ToolCommands.GetVolumeContextToolCommands());
	ToolkitBuilder->AddPalette(std::move(VolumeToolPalette));

	ToolkitBuilder->SetActivePaletteOnLoad(PaletteCommands.LoadLineContextPalette.Get());

	ToolkitBuilder->UpdateWidget();

	// If selected palette changes, make sure we are showing the palette command buttons, which may be hidden by active Tool.
	ActivePaletteChangedHandle = ToolkitBuilder->OnActivePaletteChanged.AddLambda([this]()
	{
		ToolkitBuilder->SetActivePaletteCommandsVisibility(EVisibility::Visible);
	});
}

void FPCGEditorModeToolkit::CreateWidgets()
{
	SAssignNew(ToolkitSections->ModeWarningArea, STextBlock)
	.Text(FText::GetEmpty())
	.AutoWrapText(true)
	.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
	.ColorAndOpacity(FSlateColor(FLinearColor(0.9f, 0.15f, 0.15f)))
	.Visibility(EVisibility::Collapsed);

	SAssignNew(ToolkitSections->ToolWarningArea, STextBlock)
	.Text(FText::GetEmpty())
	.AutoWrapText(true)
	.Font(FCoreStyle::GetDefaultFontStyle("Bold", 9))
	.ColorAndOpacity(FSlateColor(FLinearColor(0.9f, 0.15f, 0.15f)));

	const TSharedPtr<SVerticalBox> ToolkitWidgetVBox = SNew(SVerticalBox);
	ToolkitWidgetVBox->AddSlot().AutoHeight().HAlign(HAlign_Fill).Padding(5)
	[
		ToolkitSections->ModeWarningArea->AsShared()
	];

	SAssignNew(AcceptToolWidget, SPCGEdModeAcceptToolOverlay)
	.ActiveToolDisplayName(this, &FPCGEditorModeToolkit::GetActiveToolDisplayName)
	.ActiveToolIcon(this, &FPCGEditorModeToolkit::GetActiveToolIcon)
	.AcceptButtonLabel(LOCTEXT("AcceptButtonLabel", "Accept"))
	.CancelButtonLabel(LOCTEXT("CancelButtonLabel", "Cancel"))
	.AcceptButtonTooltip(LOCTEXT("AcceptButtonTooltip", "Confirm the tool operation and apply the result."))
	.CancelButtonTooltip(LOCTEXT("CancelButtonTooltip", "Cancel the current tool operation."))
	.IsAcceptButtonEnabled(this, &FPCGEditorModeToolkit::IsAcceptButtonEnabled)
	.IsCancelButtonEnabled(this, &FPCGEditorModeToolkit::IsCancelButtonEnabled)
	.GetAcceptButtonVisibility(this, &FPCGEditorModeToolkit::GetAcceptButtonVisibility)
	.GetCancelButtonVisibility(this, &FPCGEditorModeToolkit::GetCancelButtonVisibility)
	.OnAcceptButtonClicked(this, &FPCGEditorModeToolkit::OnAcceptButtonClicked)
	.OnCancelButtonClicked(this, &FPCGEditorModeToolkit::OnCancelButtonClicked);
}

#undef LOCTEXT_NAMESPACE
