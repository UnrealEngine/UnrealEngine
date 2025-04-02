// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMetaHumanCharacterEditorBlendToolPanel.h"

#include "AssetThumbnail.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorStyle.h"
#include "Styling/SlateBrush.h"
#include "UI/Widgets/SMetaHumanCharacterEditorPresetsView.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMetaHumanCharacterEditorBlendToolPanel"

void SMetaHumanCharacterEditorBlendToolThumbnail::Construct(const FArguments& InArgs, int32 InItemIndex)
{
	OnItemDroppedDelegate = InArgs._OnItemDropped;
	OnItemDeletedDelegate = InArgs._OnItemDeleted;
	
	ItemIndex = InItemIndex;

	DefaultBrush = FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.Rounded.DefaultBrush");
	SelectedBrush = FMetaHumanCharacterEditorStyle::Get().GetBrush("MetaHumanCharacterEditorTools.Rounded.SelectedBrush");

	ThumbnailPool = MakeShared<FAssetThumbnailPool>(128);
	AssetThumbnail = MakeShared<FAssetThumbnail>(nullptr, 256.f, 256.f, ThumbnailPool);

	FAssetThumbnailConfig ThumbnailConfig;
	ThumbnailConfig.ThumbnailLabel = EThumbnailLabel::AssetName;

	ChildSlot
		[
			SNew(SBorder)
			.BorderImage(this, &SMetaHumanCharacterEditorBlendToolThumbnail::GetBorderBrush)
			.Padding(2.f)
			[
				SNew(SVerticalBox)

				+SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(90.f)
					.WidthOverride(100.f)
					[
						SNew(SOverlay)

						// Thumbnail main section
						+SOverlay::Slot()
						[
							AssetThumbnail->MakeThumbnailWidget(ThumbnailConfig)
						]
							
						// Thumbnail overlay section
						+ SOverlay::Slot()
						.HAlign(HAlign_Right)
						.VAlign(VAlign_Top)
						[
							SNew(SVerticalBox)

							// Thumbnail delete button section
							+SVerticalBox::Slot()
							.HAlign(HAlign_Right)
							.VAlign(VAlign_Top)
							.AutoHeight()
							[
								SNew(SButton)
								.ButtonStyle(FAppStyle::Get(), "HoverHintOnly")
								.OnClicked(this, &SMetaHumanCharacterEditorBlendToolThumbnail::OnDeleteButtonClicked)
								.Visibility(this, &SMetaHumanCharacterEditorBlendToolThumbnail::GetDeleteButtonVisibility)
								[
									SNew(SImage)
									.Image(FAppStyle::Get().GetBrush("Icons.X"))
								]
							]
						]
					]
				]

				// Thumbnail Label section
				+ SVerticalBox::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.Padding(0.f, 4.f, 0.f, 0.f)
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(this, &SMetaHumanCharacterEditorBlendToolThumbnail::GetThumbnailNameAsText)
				]
			]
		];
}

FAssetData SMetaHumanCharacterEditorBlendToolThumbnail::GetThumbnailAssetData() const
{
	FAssetData AssetData;
	if (AssetThumbnail.IsValid())
	{
		AssetData = AssetThumbnail->GetAssetData();
	}

	return AssetData;
}

void SMetaHumanCharacterEditorBlendToolThumbnail::OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bIsDragging = true;

	ChildSlot.SetPadding(FMargin(-2.f));
}

void SMetaHumanCharacterEditorBlendToolThumbnail::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	bIsDragging = false;

	ChildSlot.SetPadding(FMargin(0.f));
}

FReply SMetaHumanCharacterEditorBlendToolThumbnail::OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent)
{
	bIsDragging = false;

    TSharedPtr<FAssetDragDropOp> AssetDragDropOperation = DragDropEvent.GetOperationAs<FAssetDragDropOp>();
	if (!AssetDragDropOperation.IsValid() || !AssetThumbnail.IsValid())
	{
		return FReply::Handled();
	}

	const TArray<FAssetData>& AssetsData = AssetDragDropOperation->GetAssets();
	if (!AssetsData.IsEmpty())
	{
		const FAssetData& DroppedAssetData = AssetsData[0];
		AssetThumbnail->SetAsset(DroppedAssetData);
		AssetThumbnail->SetRealTime(true);
		AssetThumbnail->RefreshThumbnail();
	}

	OnItemDroppedDelegate.ExecuteIfBound(MyGeometry, DragDropEvent, ItemIndex);
	return FReply::Handled();
}

const FSlateBrush* SMetaHumanCharacterEditorBlendToolThumbnail::GetBorderBrush() const
{
	return IsHovered() || bIsDragging ? SelectedBrush : DefaultBrush;
}

FText SMetaHumanCharacterEditorBlendToolThumbnail::GetThumbnailNameAsText() const
{
	if (AssetThumbnail.IsValid())
	{
		const FAssetData& AssetData = AssetThumbnail->GetAssetData();
		return IsValid(AssetData.GetAsset()) ? FText::FromName(AssetData.AssetName) : FText::FromString(TEXT("None"));
	}

	return FText::FromString(TEXT("None"));
}

EVisibility SMetaHumanCharacterEditorBlendToolThumbnail::GetDeleteButtonVisibility() const
{
	return AssetThumbnail.IsValid() && IsValid(AssetThumbnail->GetAsset()) ? EVisibility::Visible : EVisibility::Hidden;
}

FReply SMetaHumanCharacterEditorBlendToolThumbnail::OnDeleteButtonClicked()
{
	if (AssetThumbnail.IsValid())
	{
		AssetThumbnail->SetAsset(nullptr);
		AssetThumbnail->RefreshThumbnail();
	}
	OnItemDeletedDelegate.ExecuteIfBound(ItemIndex);
	return FReply::Handled();
}

void SMetaHumanCharacterEditorBlendToolPanel::Construct(const FArguments& InArgs, UMetaHumanCharacter* InCharacter)
{
	OnItemsActivatedDelegate = InArgs._OnItemsActivated;

	const auto CreateBlendToolThumbnail = [this, InArgs](int32 InItemIndex)
		{ 
			const TSharedRef<SMetaHumanCharacterEditorBlendToolThumbnail> BlendToolThumbnail =
				SNew(SMetaHumanCharacterEditorBlendToolThumbnail, InItemIndex)
				.OnItemDropped(InArgs._OnItemDropped)
				.OnItemDeleted(InArgs._OnItemDeleted);

			BlendToolThumbnails.Add(BlendToolThumbnail);
			return BlendToolThumbnail;
		};

	ChildSlot
		[
			SNew(SVerticalBox)

			// Blend Tool Thumbnails section
			+SVerticalBox::Slot()
			.Padding(20.f)
			.AutoHeight()
			[
				SNew(SOverlay)

				// Background image section
				+SOverlay::Slot()
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.DesiredSizeOverride(FVector2D(250.f, 250.f))
					.Image(FMetaHumanCharacterEditorStyle::Get().GetBrush(TEXT("MetaHumanCharacterEditorTools.BlendTool.Circle")))
				]

				// Thumbnails section
				+ SOverlay::Slot()
				.Padding(4.f)
				[
					SNew(SConstraintCanvas)

					+SConstraintCanvas::Slot()
					.Anchors(FAnchors(0.5f))
					.Offset(FMargin(0.f, -80.f))
					.AutoSize(true)
					[
						SNew(SBox)
						.WidthOverride(100.f)
						.HeightOverride(120.f)
						[
							CreateBlendToolThumbnail(0)
						]
					]

					+ SConstraintCanvas::Slot()
					.Anchors(FAnchors(0.5f))
					.Offset(FMargin(-90.f, 70.f))
					.AutoSize(true)
					[
						SNew(SBox)
						.WidthOverride(100.f)
						.HeightOverride(120.f)
						[
							CreateBlendToolThumbnail(1)
						]
					]

					+ SConstraintCanvas::Slot()
					.Anchors(FAnchors(0.5f))
					.Offset(FMargin(90.f, 70.f))
					.AutoSize(true)
					[
						SNew(SBox)
						.WidthOverride(100.f)
						.HeightOverride(120.f)
						[
							CreateBlendToolThumbnail(2)
						]
					]
				]
			]

			// Presets View section
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SMetaHumanCharacterEditorPresetsView)
				.AdditionalPresetPaths({ TEXT("/Game") })
				.OnItemsActivated(OnItemsActivatedDelegate)
				.ExcludedObjects({InCharacter})
			]
		];
}

TArray<FAssetData> SMetaHumanCharacterEditorBlendToolPanel::GetBlendableItems() const
{
	TArray<FAssetData> ItemsData;
	for (const TSharedPtr<SMetaHumanCharacterEditorBlendToolThumbnail>& BlendToolThumbnail : BlendToolThumbnails)
	{
		if (!BlendToolThumbnail.IsValid())
		{
			continue;
		}

		const FAssetData AssetData = BlendToolThumbnail->GetThumbnailAssetData();
		if (AssetData.IsValid())
		{
			ItemsData.Add(AssetData);
		}
	}

	return ItemsData;
}

#undef LOCTEXT_NAMESPACE
