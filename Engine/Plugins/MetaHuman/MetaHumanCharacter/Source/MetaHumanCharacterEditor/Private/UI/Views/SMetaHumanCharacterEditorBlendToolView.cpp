// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorBlendToolView.h"

#include "AssetThumbnail.h"
#include "ClassIconFinder.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Engine/Texture2D.h"
#include "ImageCoreUtils.h"
#include "ImageUtils.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Tools/MetaHumanCharacterEditorFaceEditingTools.h"
#include "Tools/MetaHumanCharacterEditorBodyEditingTools.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "UI/Widgets/SMetaHumanCharacterEditorBlendToolPanel.h"
#include "UI/Widgets/SMetaHumanCharacterEditorToolPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "SWarningOrErrorBox.h"
#include "ObjectTools.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolView"

FName SMetaHumanCharacterEditorHeadBlendToolView::HeadBlendAssetsSlotName = FName(TEXT("Head Blend"));
FName SMetaHumanCharacterEditorBodyBlendToolView::BodyBlendAssetsSlotName = FName(TEXT("Body Blend"));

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
				.VirtualFolderSlotName(HeadBlendAssetsSlotName)
				.OnItemDropped(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped)
				.OnItemDeleted(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted)
				.OnItemActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated)
				.OnOverrideItemThumbnail(this, &SMetaHumanCharacterEditorHeadBlendToolView::OnOverrideItemThumbnailBrush)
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

void SMetaHumanCharacterEditorHeadBlendToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	if (!Item.IsValid() || !Subsystem)
	{
		return;
	}

	const bool bIsLoaded = Item->AssetData.IsAssetLoaded();
	if (!bIsLoaded)
	{
		const UClass* AssetClass = FClassIconFinder::GetIconClassForAssetData(Item->AssetData);
		const FSlateBrush* ClassThumbBrush = FClassIconFinder::FindThumbnailForClass(AssetClass);
		Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(*ClassThumbBrush);
		return;
	}

	UObject* AssetObject = Item->AssetData.GetAsset();
	FObjectThumbnail* ThumbnailObject = nullptr;
	if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(AssetObject))
	{
		const FName ObjectName = Character->GetThumbnailPathFace();
		FThumbnailMap ThumbnailMap;
		ThumbnailTools::ConditionallyLoadThumbnailsForObjects({ ObjectName }, ThumbnailMap);

		if (FObjectThumbnail* FoundThumbnailObject = ThumbnailMap.Find(ObjectName))
		{
			// We need to decompress thumbnails when they're not cached
			if (FoundThumbnailObject->AccessImageData().IsEmpty() && !FoundThumbnailObject->AccessCompressedImageData().IsEmpty())
			{
				FoundThumbnailObject->DecompressImageData();
			}

			ThumbnailObject = FoundThumbnailObject;
		}
	}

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
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SMetaHumanCharacterEditorToolPanel)
			.Label(LOCTEXT("BlendSectionLabel", "Blend Preset Selection"))
			.Visibility(this, &SMetaHumanCharacterEditorBodyBlendToolView::GetBodyBlendSubToolVisibility)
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
					.VirtualFolderSlotName(BodyBlendAssetsSlotName)
					.OnItemDropped(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDropped)
					.OnItemDeleted(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemDeleted)
					.OnItemActivated(this, &SMetaHumanCharacterEditorBlendToolView::OnBlendToolItemActivated)
					.OnOverrideItemThumbnail(this, &SMetaHumanCharacterEditorBodyBlendToolView::OnOverrideItemThumbnailBrush)
				]

				// Blend type
				+ SVerticalBox::Slot()
				.MinHeight(24.f)
				.Padding(2.f, 0.f)
				.AutoHeight()
				[
					CreatePropertyComboBoxWidget<EBodyBlendOptions>(TEXT("Blend Type"), BodyBlendToolProperties->BlendOptions, BlendOptionsProperty, BodyBlendToolProperties)
				]
			]
		]
		+SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SWarningOrErrorBox)
			.AutoWrapText(false)
			.Visibility(this,  &SMetaHumanCharacterEditorBodyBlendToolView::GetFixedBodyWarningVisibility)
			.MessageStyle(EMessageStyle::Warning)
			.Message(LOCTEXT("MetaHumanBodyBlendFixedWarning", "This Asset uses a Fixed Body type, Fixed Body types can't\n"
															"be modified or used for blending without fitting them first to\n"
															"the Parametric Model. This is an approximation and can\n"
															"result in some visual differences."))
		]
		+ SVerticalBox::Slot()
		.Padding(4.f)
		.AutoHeight()
		[
			SNew(SMetaHumanCharacterEditorToolPanel)
			.Label(LOCTEXT("BlendToolFixedBodyTypeLabel", "Fixed Body Type"))
			.Visibility(this,  &SMetaHumanCharacterEditorBodyBlendToolView::GetFixedBodyWarningVisibility)
			.Content()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.Padding(4.f)
				[
					SNew(SButton)
					.OnClicked(this, &SMetaHumanCharacterEditorBodyBlendToolView::OnPerformParametricFitButtonClicked)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						SNew(STextBlock)
						.Text(LOCTEXT("PerformParametricFit", "Perform Parametric Fit"))
					]
				]
			]
		];
	
	return BlendToolSectionWidget;
}

void SMetaHumanCharacterEditorBodyBlendToolView::OnOverrideItemThumbnailBrush(TSharedPtr<FMetaHumanCharacterAssetViewItem> Item) const
{
	UMetaHumanCharacterEditorSubsystem* Subsystem = UMetaHumanCharacterEditorSubsystem::Get();
	if (!Item.IsValid() || !Subsystem)
	{
		return;
	}

	const bool bIsLoaded = Item->AssetData.IsAssetLoaded();
	if (!bIsLoaded)
	{
		const UClass* AssetClass = FClassIconFinder::GetIconClassForAssetData(Item->AssetData);
		const FSlateBrush* ClassThumbBrush = FClassIconFinder::FindThumbnailForClass(AssetClass);
		Item->ThumbnailImageOverride = FDeferredCleanupSlateBrush::CreateBrush(*ClassThumbBrush);
		return;
	}

	UObject* AssetObject = Item->AssetData.GetAsset();
	FObjectThumbnail* ThumbnailObject = nullptr;
	if (UMetaHumanCharacter* Character = Cast<UMetaHumanCharacter>(AssetObject))
	{
		const FName ObjectName = Character->GetThumbnailPathBody();
		FThumbnailMap ThumbnailMap;
		ThumbnailTools::ConditionallyLoadThumbnailsForObjects({ ObjectName }, ThumbnailMap);

		if (FObjectThumbnail* FoundThumbnailObject = ThumbnailMap.Find(ObjectName))
		{
			// We need to decompress thumbnails when they're not cached
			if (FoundThumbnailObject->AccessImageData().IsEmpty() && !FoundThumbnailObject->AccessCompressedImageData().IsEmpty())
			{
				FoundThumbnailObject->DecompressImageData();
			}

			ThumbnailObject = FoundThumbnailObject;
		}
	}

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

EVisibility SMetaHumanCharacterEditorBodyBlendToolView::GetBodyBlendSubToolVisibility() const
{
	UMetaHumanCharacterEditorBodyBlendToolProperties* BodyBlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(GetToolProperties());
	if (IsValid(BodyBlendToolProperties))
	{
		if (!BodyBlendToolProperties->IsFixedBodyType())
		{
			return EVisibility::Visible;
		}
	}

	return EVisibility::Collapsed;
}

EVisibility SMetaHumanCharacterEditorBodyBlendToolView::GetFixedBodyWarningVisibility() const
{
	UMetaHumanCharacterEditorBodyBlendToolProperties* BodyBlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(GetToolProperties());
	if (IsValid(BodyBlendToolProperties))
	{
		if (BodyBlendToolProperties->IsFixedBodyType())
		{
			return EVisibility::Visible;
		}
	}

	return EVisibility::Collapsed;
}

FReply SMetaHumanCharacterEditorBodyBlendToolView::OnPerformParametricFitButtonClicked() const
{
	UMetaHumanCharacterEditorBodyBlendToolProperties* BodyBlendToolProperties = Cast<UMetaHumanCharacterEditorBodyBlendToolProperties>(GetToolProperties());
	BodyBlendToolProperties->PerformParametricFit();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
