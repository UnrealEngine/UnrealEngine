// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMetaHumanConformFromTemplateToolWidget.h"

#include "Tools/MetaHumanConformFromTemplateInteractiveTool.h"

#include "IDetailsView.h"
#include "Input/Reply.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Layout/Margin.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanConformFromTemplateToolWidget"

namespace
{
	/** Height of the pinned action row, matching the assembly tool's run section. */
	constexpr float ConformActionRowHeight = 50.0f;
	constexpr float ConformActionRowPadding = 10.0f;
	constexpr float ConformActionButtonPadding = 4.0f;
}

SMetaHumanConformFromTemplateToolWidget::SMetaHumanConformFromTemplateToolWidget() = default;
SMetaHumanConformFromTemplateToolWidget::~SMetaHumanConformFromTemplateToolWidget() = default;

void SMetaHumanConformFromTemplateToolWidget::Construct(const FArguments& InArgs, TNotNull<UMetaHumanConformFromTemplateInteractiveTool*> InTool)
{
	ToolWeak = InTool;

	// Read once: the character's body mode cannot change while a tool is active.
	bHasBodyModel = InTool->HasBodyModel();

	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));

	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;

	// Routes edits back into the tool. See NotifyPostChange.
	DetailsViewArgs.NotifyHook = this;

	DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	// No property-visibility delegate: the tool builds PartSlots, so a part the character lacks has no row.

	DetailsView->SetObject(InTool->Properties);

	ChildSlot
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(4.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(STextBlock).Text_Lambda([this]()
				{
					const auto* Tool = ToolWeak.Get();
					return Tool ? Tool->GetTargetPreviewStatus() : FText::GetEmpty();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(LOCTEXT("CancelPreview", "Cancel"))
				.Visibility_Lambda([this]()
				{
					const auto* Tool = ToolWeak.Get();
					return Tool && Tool->IsTargetPreviewBusy() ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.OnClicked_Lambda([this]()
				{
					if (auto* Tool = ToolWeak.Get()) { Tool->CancelTargetPreview(); }
					return FReply::Handled();
				})
			]
		]

		// The details view scrolls on its own. This keeps the actions fixed below it.
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			DetailsView.ToSharedRef()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			CreateActionSection()
		]
	];

	InTool->OnPropertyModifiedDirectlyByTool.AddSP(this, &SMetaHumanConformFromTemplateToolWidget::HandlePropertyModifiedDirectlyByTool);

	RefreshActionState();
}

TSharedRef<SWidget> SMetaHumanConformFromTemplateToolWidget::CreateActionSection()
{
	return
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush(TEXT("ToolPanel.GroupBorder")))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(ConformActionRowHeight)
				.HAlign(HAlign_Fill)
				.Padding(ConformActionRowPadding)

				// On the box, not the button: a disabled button blocks hover, so its tooltip would never show.
				.ToolTipText_Lambda([this]() { return CannotConformReason; })
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), TEXT("FlatButton.Success"))
					.ForegroundColor(FLinearColor::White)
					.IsEnabled_Lambda([this]() { return bCanConform; })
					.OnClicked(this, &SMetaHumanConformFromTemplateToolWidget::HandleConformClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("ConformButton", "Conform"))
						.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
					]
				]
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SBox)
				.HeightOverride(ConformActionRowHeight)
				.HAlign(HAlign_Fill)
				.Padding(FMargin(ConformActionRowPadding, 0.0f, ConformActionRowPadding, ConformActionRowPadding))
				.Visibility(this, &SMetaHumanConformFromTemplateToolWidget::GetBodyActionVisibility)
				[
					SNew(SHorizontalBox)

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.Padding(FMargin(0.0f, 0.0f, ConformActionButtonPadding, 0.0f))
					[
						SNew(SBox)
						.ToolTipText_Lambda([this]() { return CannotImportBodyMeshReason; })
						[
							SNew(SButton)
							.IsEnabled_Lambda([this]() { return bCanImportBodyMesh; })
							.OnClicked(this, &SMetaHumanConformFromTemplateToolWidget::HandleImportBodyMeshClicked)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ImportBodyMeshButton", "Import Mesh"))
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
							]
						]
					]

					+ SHorizontalBox::Slot()
					.FillWidth(1.0f)
					.Padding(FMargin(ConformActionButtonPadding, 0.0f, 0.0f, 0.0f))
					[
						SNew(SBox)
						.ToolTipText_Lambda([this]() { return CannotImportBodyJointsReason; })
						[
							SNew(SButton)
							.IsEnabled_Lambda([this]() { return bCanImportBodyJoints; })
							.OnClicked(this, &SMetaHumanConformFromTemplateToolWidget::HandleImportBodyJointsClicked)
							.HAlign(HAlign_Center)
							.VAlign(VAlign_Center)
							[
								SNew(STextBlock)
								.Text(LOCTEXT("ImportBodyJointsButton", "Import Joints"))
								.Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
							]
						]
					]
				]
			]
		];
}

EVisibility SMetaHumanConformFromTemplateToolWidget::GetBodyActionVisibility() const
{
	return bHasBodyModel ? EVisibility::Visible : EVisibility::Collapsed;
}

void SMetaHumanConformFromTemplateToolWidget::RefreshActionState()
{
	bCanConform = false;
	bCanImportBodyMesh = false;
	bCanImportBodyJoints = false;
	CannotConformReason = FText::GetEmpty();
	CannotImportBodyMeshReason = FText::GetEmpty();
	CannotImportBodyJointsReason = FText::GetEmpty();

	const UMetaHumanConformFromTemplateInteractiveTool* Tool = ToolWeak.Get();
	if (!Tool)
	{
		CannotConformReason = LOCTEXT("CannotAct_NoTool", "The conform tool is no longer available.");
		CannotImportBodyMeshReason = CannotConformReason;
		CannotImportBodyJointsReason = CannotConformReason;
		return;
	}

	bCanConform = Tool->CanConform(CannotConformReason);
	bCanImportBodyMesh = Tool->CanImportBodyMesh(CannotImportBodyMeshReason);
	bCanImportBodyJoints = Tool->CanImportBodyJoints(CannotImportBodyJointsReason);
}

void SMetaHumanConformFromTemplateToolWidget::NotifyPostChange(const FPropertyChangedEvent& PropertyChangedEvent, FProperty* PropertyThatChanged)
{
	UMetaHumanConformFromTemplateInteractiveTool* Tool = ToolWeak.Get();
	if (!Tool)
	{
		return;
	}

	// Vector axis edits report the axis as PropertyThatChanged. Route the owning
	// property so controls such as TargetMeshOffset update while dragging an axis.
	Tool->OnPropertyModified(Tool->Properties,
		PropertyChangedEvent.MemberProperty
			&& (PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, TargetMeshOffset)
				|| PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, TargetMeshColor)
				|| PropertyChangedEvent.MemberProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UMetaHumanConformFromTemplateInteractiveToolProperties, MetaHumanMeshColor))
			? PropertyChangedEvent.MemberProperty : PropertyThatChanged);

	// Keeps the buttons in step with edits made through this panel.
	RefreshActionState();
}

void SMetaHumanConformFromTemplateToolWidget::HandlePropertyModifiedDirectlyByTool(UObject* PropertySet)
{
	if (!DetailsView.IsValid())
	{
		return;
	}

	// A full rebuild rather than a repaint: which rows belong in the panel has changed.
	DetailsView->ForceRefresh();

	RefreshActionState();
}

FReply SMetaHumanConformFromTemplateToolWidget::HandleConformClicked()
{
	if (UMetaHumanConformFromTemplateInteractiveTool* Tool = ToolWeak.Get())
	{
		Tool->Conform();
		RefreshActionState();
	}

	return FReply::Handled();
}

FReply SMetaHumanConformFromTemplateToolWidget::HandleImportBodyMeshClicked()
{
	if (UMetaHumanConformFromTemplateInteractiveTool* Tool = ToolWeak.Get())
	{
		Tool->ImportBodyMesh();
		RefreshActionState();
	}

	return FReply::Handled();
}

FReply SMetaHumanConformFromTemplateToolWidget::HandleImportBodyJointsClicked()
{
	if (UMetaHumanConformFromTemplateInteractiveTool* Tool = ToolWeak.Get())
	{
		Tool->ImportBodyJoints();
		RefreshActionState();
	}

	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
