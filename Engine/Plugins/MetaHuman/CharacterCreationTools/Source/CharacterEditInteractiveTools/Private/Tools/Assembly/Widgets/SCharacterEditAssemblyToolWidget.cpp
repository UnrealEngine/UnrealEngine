// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/Assembly/Widgets/SCharacterEditAssemblyToolWidget.h"
#include "Assembly/CharacterEditAssemblyTool.h"
#include "Tools/Assembly/CharacterEditAssemblyInteractiveTool.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "Input/Reply.h"
#include "Modules/ModuleManager.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SCharacterEditAssemblyToolWidget"

SCharacterEditAssemblyToolWidget::SCharacterEditAssemblyToolWidget() = default;
SCharacterEditAssemblyToolWidget::~SCharacterEditAssemblyToolWidget() = default;

void SCharacterEditAssemblyToolWidget::Construct(const FArguments& InArgs, TNotNull<UCharacterEditAssemblyInteractiveTool*> InTool)
{
	ToolWeak = InTool;
	HostToolWeak = InTool->HostTool;

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	// Routes edits to the tool. See NotifyPostChange.
	DetailsViewArgs.NotifyHook = this;

	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->SetObject(InTool->Properties);

	ChildSlot
	[
		SNew(SVerticalBox)

		// The details view scrolls on its own. This keeps the button fixed below it.
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			DetailsView.ToSharedRef()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			CreateRunSection()
		]
	];

	if (UCharacterEditAssemblyTool* HostTool = HostToolWeak.Get())
	{
		HostTool->OnChanged.AddSPLambda(this, [this](FConstStructView)
		{
			RefreshRunState();
		});
	}

	InTool->OnPropertyModifiedDirectlyByTool.AddSP(this, &SCharacterEditAssemblyToolWidget::HandlePropertyModifiedDirectlyByTool);

	RefreshRunState();
}

TSharedRef<SWidget> SCharacterEditAssemblyToolWidget::CreateRunSection()
{
	return
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		[
			SNew(SBox)
			.HeightOverride(50.f)
			.HAlign(HAlign_Fill)
			.Padding(10.f)

			// On the box, not the button: a disabled button blocks hover, so a tooltip on it would never show.
			.ToolTipText_Lambda([this]() { return GetRunButtonToolTipText(); })
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "FlatButton.Success")
				.ForegroundColor(FLinearColor::White)
				.IsEnabled_Lambda([this]() { return bCanRun; })
				.OnClicked(this, &SCharacterEditAssemblyToolWidget::HandleRunClicked)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &SCharacterEditAssemblyToolWidget::GetRunButtonText)
					.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				]
			]
		];
}

void SCharacterEditAssemblyToolWidget::RefreshRunState()
{
	const UCharacterEditAssemblyTool* HostTool = HostToolWeak.Get();
	const UCharacterEditAssemblyInteractiveTool* Tool = ToolWeak.Get();

	bCanRun = false;
	CannotRunReason = FText::GetEmpty();

	if (!HostTool || !Tool)
	{
		CannotRunReason = LOCTEXT("CannotRun_NoTool", "The assembly tool is no longer available.");
		return;
	}

	// Uses the host's own wording for the reason, with a fallback: a disabled button whose tooltip is empty
	// tells the user nothing.
	FText FailureReason;
	if (!HostTool->CanRunPipeline(FailureReason))
	{
		CannotRunReason = FailureReason.IsEmpty()
			? LOCTEXT("CannotRun_Unspecified", "The assembly tool cannot run right now.")
			: FailureReason;
		return;
	}

	// Checked here, not by the host: the host accepts any appearance key without checking it.
	if (!Tool->IsAppearanceValid())
	{
		CannotRunReason = LOCTEXT("CannotRun_InvalidAppearance", "Select an appearance to assemble with.");
		return;
	}

	bCanRun = true;
}

void SCharacterEditAssemblyToolWidget::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	UCharacterEditAssemblyInteractiveTool* Tool = ToolWeak.Get();
	if (!Tool)
	{
		return;
	}

	Tool->OnPropertyModified(Tool->Properties, PropertyThatChanged);

	// Keeps the button in step with edits made through this panel. The host broadcasts OnChanged for the
	// ones it persists, but not for a purely local edit, so this covers both.
	RefreshRunState();
}

void SCharacterEditAssemblyToolWidget::HandlePropertyModifiedDirectlyByTool(UObject* PropertySet)
{
	if (!DetailsView.IsValid())
	{
		return;
	}

	// The tool changed the property set behind this panel's back. The cached rows now show old values, and
	// a rejected pipeline class can also change which rows belong here, so this rebuilds them.
	DetailsView->ForceRefresh();

	RefreshRunState();
}

FReply SCharacterEditAssemblyToolWidget::HandleRunClicked()
{
	if (UCharacterEditAssemblyInteractiveTool* Tool = ToolWeak.Get())
	{
		Tool->RunAssembly();
	}

	return FReply::Handled();
}

FText SCharacterEditAssemblyToolWidget::GetRunButtonText() const
{
	const UCharacterEditAssemblyTool* HostTool = HostToolWeak.Get();
	if (HostTool && HostTool->bIsRunningPipeline)
	{
		return LOCTEXT("AssembleButtonText_Running", "Assembling...");
	}

	return LOCTEXT("AssembleButtonText", "Assemble");
}

FText SCharacterEditAssemblyToolWidget::GetRunButtonToolTipText() const
{
	return CannotRunReason;
}

#undef LOCTEXT_NAMESPACE