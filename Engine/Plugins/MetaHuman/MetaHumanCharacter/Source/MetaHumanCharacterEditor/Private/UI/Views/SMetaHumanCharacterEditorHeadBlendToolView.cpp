// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorHeadBlendToolView.h"

#include "Tools/MetaHumanCharacterEditorHeadBlendTool.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolView"

void SMetaHumanCharacterEditorHeadBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorHeadBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadBlendToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorHeadBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorHeadBlendTool>(Tool);
	return IsValid(BlendTool) ? BlendTool->GetBlendToolProperties() : nullptr;
}

void SMetaHumanCharacterEditorHeadBlendToolView::MakeToolView()
{
	if (ToolViewScrollBox.IsValid())
	{
		ToolViewScrollBox->AddSlot()
			.VAlign(VAlign_Top)
			[
				SNew(SVerticalBox)

				+ SVerticalBox::Slot()
				.Padding(4.f)
				.AutoHeight()
				[
					CreateHeadBlendToolViewBlendPanelSection()
				]
			];
	}
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadBlendToolView::CreateHeadBlendToolViewBlendPanelSection()
{
	const TSharedRef<SWidget> BlendToolSectionWidget =
		SNew(SMetaHumanCharacterEditorToolPanel)
		.Label(LOCTEXT("BlendSectionLabel", "Blend Preset Selection"))
		.Content()
		[
			SNew(SVerticalBox)

			// Presets tile view section
			+ SVerticalBox::Slot()
			.HAlign(HAlign_Fill)
			.VAlign(VAlign_Fill)
			.Padding(4.f)
			.AutoHeight()
			[
				SAssignNew(BlendToolPanel, SMetaHumanCharacterEditorBlendToolPanel)
				.OnItemDropped(this, &SMetaHumanCharacterEditorHeadBlendToolView::OnBlendToolItemDropped)
			]
		];

	return BlendToolSectionWidget;
}

void SMetaHumanCharacterEditorHeadBlendToolView::OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	// TODO: implementing the logic to work when an item is dropped in the blend tool
}

#undef LOCTEXT_NAMESPACE
