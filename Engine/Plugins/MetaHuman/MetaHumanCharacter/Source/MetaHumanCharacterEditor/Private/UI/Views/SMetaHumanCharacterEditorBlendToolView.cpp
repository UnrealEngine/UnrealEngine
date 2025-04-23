// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorBlendToolView.h"

#include "AssetThumbnail.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Engine/Texture2D.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "MetaHumanCharacter.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"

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

void SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item)
{
	UMetaHumanCharacterEditorMeshBlendTool* BlendTool = Cast<UMetaHumanCharacterEditorMeshBlendTool>(Tool);
	if (BlendTool && Item.IsValid())
	{
		const FAssetData AssetData = Item->AssetData;
		if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(AssetData.GetAsset()))
		{
			BlendTool->BlendToMetaHumanCharacterPreset(Character);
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
	FProperty* BlendSymmetricallyProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorFaceBlendToolProperties, bBlendSymmetrically));
	FProperty* BlendOptionsProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorFaceBlendToolProperties, BlendOptions));
	FProperty* GlobalDeltaProperty = UMetaHumanCharacterEditorFaceBlendToolProperties::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMetaHumanCharacterEditorMeshBlendToolProperties, GlobalDelta));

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
				.OnItemActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated)
				.OnOverrideItemThumbnail(this, &SMetaHumanCharacterEditorHeadBlendToolView::OnOverrideItemThumbnailBrush, Character)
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

			// Global delta
			+ SVerticalBox::Slot()
			.MinHeight(24.f)
			.Padding(2.f, 0.f)
			.AutoHeight()
			[
				CreatePropertySpinBoxWidget(TEXT("Global Delta"), GlobalDeltaProperty, FaceBlendToolProperties)
			]
		];

	return BlendToolSectionWidget;
}

void SMetaHumanCharacterEditorHeadBlendToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, UMetaHumanCharacter* Character) const
{
	if (!Item.IsValid() || !Character)
	{
		return;
	}

	const FObjectThumbnail* ThumbnailObject = Character->GetFaceThumbnail();
	if (ThumbnailObject)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(
			ThumbnailObject->GetImageWidth(),
			ThumbnailObject->GetImageHeight(),
			FImageCoreUtils::GetPixelFormatForRawImageFormat(ThumbnailObject->GetImage().Format),
			NAME_None,
			ThumbnailObject->GetUncompressedImageData());

		if (Texture)
		{
			Texture->UpdateResource();
			Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(Texture);
		}
	}
}

void SMetaHumanCharacterEditorBodyBlendToolView::Construct(const FArguments& InArgs, UMetaHumanCharacterEditorMeshBlendTool* InTool)
{
	SMetaHumanCharacterEditorToolView::Construct(SMetaHumanCharacterEditorToolView::FArguments(), InTool);
}

TSharedRef<SWidget> SMetaHumanCharacterEditorBodyBlendToolView::CreateBlendToolViewBlendPanelSection()
{
	UMetaHumanCharacterEditorBodyBlendToolProperties* BodyBlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(GetToolProperties());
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
				.OnItemActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated)
				.OnOverrideItemThumbnail(this, &SMetaHumanCharacterEditorBodyBlendToolView::OnOverrideItemThumbnailBrush, Character)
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

void SMetaHumanCharacterEditorBodyBlendToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item, UMetaHumanCharacter* Character) const
{
	if (!Item.IsValid() || !Character)
	{
		return;
	}

	const FObjectThumbnail* ThumbnailObject = Character->GetBodyThumbnail();
	if (ThumbnailObject)
	{
		UTexture2D* Texture = UTexture2D::CreateTransient(
			ThumbnailObject->GetImageWidth(),
			ThumbnailObject->GetImageHeight(),
			FImageCoreUtils::GetPixelFormatForRawImageFormat(ThumbnailObject->GetImage().Format),
			NAME_None,
			ThumbnailObject->GetUncompressedImageData());

		if (Texture)
		{
			Texture->UpdateResource();
			Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(Texture);
		}
	}
}

#undef LOCTEXT_NAMESPACE
