// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorHeadBlendToolView.h"

#include "Tools/MetaHumanCharacterEditorMeshEditingTools.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "MetaHumanCharacter.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolView"

void SMetaHumanCharacterEditorHeadBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorHeadBlendToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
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
	UMetaHumanCharacterEditorMeshBlendToolProperties* BlendToolProperties = Cast<UMetaHumanCharacterEditorMeshBlendToolProperties>(GetToolProperties());
	FProperty* BlendAllRegionsProperty = UMetaHumanCharacterEditorMeshBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshBlendToolProperties, bBlendAllRegions));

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

			// Blend all regions check box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Blend all regions"), BlendAllRegionsProperty, BlendToolProperties)
			]
		];

	return BlendToolSectionWidget;
}

void SMetaHumanCharacterEditorHeadBlendToolView::OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	// TODO: implementing the logic to work when an item is dropped in the blend tool
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	TSharedPtr<FAssetDragDropOp> AssetDragDropOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (AssetDragDropOperation.IsValid())
	{
		const TArray<FAssetData>& AssetsData = AssetDragDropOperation->GetAssets();
		if (!AssetsData.IsEmpty())
		{
			const FAssetData& DroppedAssetData = AssetsData[0];
			if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(DroppedAssetData.GetAsset()))
			{
				BlendTool->AddMetaHumanCharacterPreset(Character);
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
