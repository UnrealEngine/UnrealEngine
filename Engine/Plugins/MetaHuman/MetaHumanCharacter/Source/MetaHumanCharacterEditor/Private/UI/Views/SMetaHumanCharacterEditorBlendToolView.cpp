// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorBlendToolView.h"

#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "MetaHumanCharacter.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolView"

void SMetaHumanCharacterEditorBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

void SMetaHumanCharacterEditorBlendToolView::MakeToolView()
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
					CreateBlendToolViewBlendPanelSection()
				]
			];
	}
}

UInteractiveToolPropertySet* SMetaHumanCharacterEditorBlendToolView::GetToolProperties() const
{
	const UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	return IsValid(BlendTool) ? BlendTool->GetBlendToolProperties() : nullptr;
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent, int32 InItemIndex)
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
				BlendTool->AddMetaHumanCharacterPreset(Character, InItemIndex);
			}
		}
	}
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted(int32 InItemIndex)
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (BlendTool)
	{
		BlendTool->RemoveMetaHumanCharacterPreset(InItemIndex);
	}
}

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemsActivated(TArrayView<const FContentBrowserItem> ActivatedItems, EAssetTypeActivationMethod::Type ActivationMethod)
{
	if (ActivationMethod != EAssetTypeActivationMethod::Type::DoubleClicked)
	{
		return;
	}

	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (BlendTool)
	{
		for (const FContentBrowserItem& BrowserItem : ActivatedItems)
		{
			FString ItemFilename;
			if (BrowserItem.GetItemPhysicalPath(ItemFilename) && FPaths::FileExists(ItemFilename))
			{
				const FNameBuilder ItemInternalPath(BrowserItem.GetInternalPath());
				const FStringView AssetPath(ItemInternalPath);
				const FAssetData AssetData = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(AssetPath));

				if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(AssetData.GetAsset()))
				{
					BlendTool->BlendToMetaHumanCharacterPreset(Character);
				}
			}
		}
	}
}


void SMetaHumanCharacterEditorHeadBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorHeadBlendToolView::CreateBlendToolViewBlendPanelSection()
{
	UMetaHumanCharacterEditorFaceBlendToolProperties* FaceBlendToolProperties = Cast<UMetaHumanCharacterEditorFaceBlendToolProperties>(GetToolProperties());
	FProperty* BlendAllRegionsProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshBlendToolProperties, bBlendAllRegions));
	FProperty* BlendSymmetricallyProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorFaceBlendToolProperties, bBlendSymmetrically));
	FProperty* BlendOptionsProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorFaceBlendToolProperties, BlendOptions));

	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(BlendTool->GetTarget());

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
				SAssignNew(BlendToolPanel, SMetaHumanCharacterEditorBlendToolPanel, Character)
				.OnItemDropped(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped)
				.OnItemDeleted(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted)
				.OnItemsActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemsActivated)
			]

			// Blend all regions check box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Blend all regions"), BlendAllRegionsProperty, FaceBlendToolProperties)
			]
			
			// Blend symmetrically check box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Blend Symmetry"), BlendSymmetricallyProperty, FaceBlendToolProperties)
			]

			// Blend options
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EBlendOptions>(TEXT("Blend Space"), FaceBlendToolProperties->BlendOptions, BlendOptionsProperty, FaceBlendToolProperties)
			]
		];

	return BlendToolSectionWidget;
}

void SMetaHumanCharacterEditorBodyBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorBodyBlendToolView::CreateBlendToolViewBlendPanelSection()
{
	UMetaHumanCharacterEditorBodyBlendToolProperties* BodyBlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(GetToolProperties());
	FProperty* BlendAllRegionsProperty = UMetaHumanCharacterEditorBodyBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorBodyBlendToolProperties, bBlendAllRegions));
	FProperty* BlendOptionsProperty = UMetaHumanCharacterEditorBodyBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorBodyBlendToolProperties, BlendOptions));

	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(BlendTool->GetTarget());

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
				SAssignNew(BlendToolPanel, SMetaHumanCharacterEditorBlendToolPanel, Character)
				.OnItemDropped(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped)
				.OnItemDeleted(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted)
				.OnItemsActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemsActivated)
			]

			// Blend all regions check box section
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyCheckBoxWidget(TEXT("Blend all regions"), BlendAllRegionsProperty, BodyBlendToolProperties)
			]

			// Blend type
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertyComboBoxWidget<EBodyBlendOptions>(TEXT("Blend Type"), BodyBlendToolProperties->BlendOptions, BlendOptionsProperty, BodyBlendToolProperties)
			]
		];

	return BlendToolSectionWidget;
}

#undef LOCTEXT_NAMESPACE
