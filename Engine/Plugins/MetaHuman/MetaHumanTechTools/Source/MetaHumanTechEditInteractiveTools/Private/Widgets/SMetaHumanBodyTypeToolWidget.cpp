// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SMetaHumanBodyTypeToolWidget.h"

#include "AssetThumbnail.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"
#include "Engine/Texture2D.h"
#include "MetaHumanSkeletalMeshEditTool.h"
#include "MetaHumanSkeletalMeshEditToolConfig.h"
#include "Slate/DeferredCleanupSlateBrush.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/STileView.h"

#define LOCTEXT_NAMESPACE "SMetaHumanBodyTypeToolWidget"

SMetaHumanBodyTypeToolWidget::SMetaHumanBodyTypeToolWidget() = default;

namespace
{
	constexpr float BodyTypeThumbnailSize = 128.0f;

	/** Padding around the title, tiles, and empty-state message. */
	constexpr float BodyTypePanelPadding = 8.0f;

	// Keep these dimensions aligned with SCharacterWardrobeSection::OnGenerateItemTile.
	constexpr float BodyTypeTileTextHeight = 34.0f;
	constexpr float BodyTypeTilePadding = 2.0f;

	/**
	 * Include row and card padding so the item bounds do not clip the selection highlight.
	 */
	constexpr float BodyTypeTileWidth = BodyTypeThumbnailSize + BodyTypeTilePadding * 4.0f;
	constexpr float BodyTypeTileHeight = BodyTypeThumbnailSize + BodyTypeTileTextHeight + BodyTypeTilePadding * 4.0f;
	constexpr int32 BodyTypeThumbnailPoolSize = 16;
}

void SMetaHumanBodyTypeToolWidget::Construct(const FArguments& InArgs, UMetaHumanSkeletalMeshEditTool* InTool)
{
	ToolWeak = InTool;
	ThumbnailPool = MakeShared<FAssetThumbnailPool>(BodyTypeThumbnailPoolSize);

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
		.Padding(2.0f)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(BodyTypePanelPadding, BodyTypePanelPadding, BodyTypePanelPadding, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("BodyTypeTitle", "Body Type"))
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.BoldFont"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(STextBlock)
				.Text(this, &SMetaHumanBodyTypeToolWidget::GetBodyCountText)
				.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.0f)
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot()
			.Padding(BodyTypePanelPadding)
			[
				SAssignNew(TileView, STileView<TSharedPtr<FMetaHumanBodyTypeTileItem>>)
				.ListItemsSource(&Items)
				.Visibility(this, &SMetaHumanBodyTypeToolWidget::GetTileViewVisibility)
				.SelectionMode(ESelectionMode::Single)
				.ClearSelectionOnClick(false)
				.ItemAlignment(EListItemAlignment::EvenlyDistributed)
				.ItemWidth(BodyTypeTileWidth)
				.ItemHeight(BodyTypeTileHeight)
				.OnGenerateTile(this, &SMetaHumanBodyTypeToolWidget::GenerateTile)
				.OnSelectionChanged(this, &SMetaHumanBodyTypeToolWidget::OnSelectionChanged)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(BodyTypePanelPadding)
		[
			SNew(STextBlock)
			.Visibility(this, &SMetaHumanBodyTypeToolWidget::GetEmptyStateVisibility)
			.Text(LOCTEXT("NoBodyTypes", "No fixed body types are available."))
			.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
		]
		]
	];

	if (InTool)
	{
		MeshTargetsChangedHandle = InTool->OnTargetsInvalidated.AddSP(this, &SMetaHumanBodyTypeToolWidget::HandleMeshTargetsChanged);
	}

	RebuildItems();
}

FText SMetaHumanBodyTypeToolWidget::GetBodyCountText() const
{
	return FText::Format(LOCTEXT("BodyTypeCount", "{0} available"), Items.Num());
}

EVisibility SMetaHumanBodyTypeToolWidget::GetTileViewVisibility() const
{
	return Items.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible;
}

EVisibility SMetaHumanBodyTypeToolWidget::GetEmptyStateVisibility() const
{
	return Items.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed;
}

SMetaHumanBodyTypeToolWidget::~SMetaHumanBodyTypeToolWidget()
{
	if (UMetaHumanSkeletalMeshEditTool* Tool = ToolWeak.Get())
	{
		Tool->OnTargetsInvalidated.Remove(MeshTargetsChangedHandle);
	}
}

void SMetaHumanBodyTypeToolWidget::HandleMeshTargetsChanged()
{
	RebuildItems();
}

void SMetaHumanBodyTypeToolWidget::RebuildItems()
{
	OwnedThumbnailBrushes.Reset();
	Items.Reset();

	UMetaHumanSkeletalMeshEditTool* Tool = ToolWeak.Get();
	if (!Tool || !TileView.IsValid())
	{
		return;
	}

	TSharedPtr<FMetaHumanBodyTypeTileItem> SelectedItem;
	const FName SelectedBodyMesh = Tool->GetSelectedBodyMesh();
	for (const FMetaHumanIdentityBodyMesh& BodyMesh : Tool->GetAvailableBodyMeshes())
	{
		TSharedPtr<FMetaHumanBodyTypeTileItem> Item = MakeShared<FMetaHumanBodyTypeTileItem>();
		Item->Name = BodyMesh.Name;
		Item->DisplayName = BodyMesh.DisplayName.IsEmpty() ? FText::FromName(BodyMesh.Name) : BodyMesh.DisplayName;
		Item->MeshPath = BodyMesh.Mesh.ToSoftObjectPath();

		if (UTexture2D* ThumbnailTexture = BodyMesh.Thumbnail.LoadSynchronous())
		{
			const TSharedRef<FDeferredCleanupSlateBrush> ThumbnailBrush = FDeferredCleanupSlateBrush::CreateBrush(ThumbnailTexture);
			OwnedThumbnailBrushes.Add(ThumbnailBrush);
			Item->Thumbnail = ThumbnailBrush->GetSlateBrush();
		}

		if (Item->Name == SelectedBodyMesh)
		{
			SelectedItem = Item;
		}
		Items.Add(Item);
	}

	TileView->RequestListRefresh();
	if (SelectedItem.IsValid())
	{
		bUpdatingSelection = true;
		TileView->SetSelection(SelectedItem, ESelectInfo::Direct);
		bUpdatingSelection = false;
	}
}

TSharedRef<ITableRow> SMetaHumanBodyTypeToolWidget::GenerateTile(
	TSharedPtr<FMetaHumanBodyTypeTileItem> InItem,
	const TSharedRef<STableViewBase>& InOwnerTable)
{
	return SNew(STableRow<TSharedPtr<FMetaHumanBodyTypeTileItem>>, InOwnerTable)
		.Padding(BodyTypeTilePadding)
		[
			SNew(SBorder)
			// Keep the authored brush tint; foreground tint would hide the card's shading.
			.BorderImage(FAppStyle::Get().GetBrush("ToolPanel.GroupBorder"))
			.Padding(2.0f)
			.ToolTipText(InItem->DisplayName)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					// Plain thumbnail textures need a background to separate them from the card.
					SNew(SBorder)
					.BorderImage(FAppStyle::Get().GetBrush("ContentBrowser.AssetTileItem.ThumbnailAreaBackground"))
					.Padding(0.0f)
					.HAlign(HAlign_Center)
					.VAlign(VAlign_Center)
					[
						MakeThumbnail(*InItem)
					]
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(SBox)
					.HeightOverride(BodyTypeTileTextHeight)
					[
						SNew(SBorder)
						.BorderImage(FAppStyle::Get().GetBrush("ContentBrowser.AssetTileItem.AssetContent"))
						.Padding(FMargin(4.0f, 2.0f))
						.VAlign(VAlign_Top)
						[
							SNew(STextBlock)
							.Text(InItem->DisplayName)
							.OverflowPolicy(ETextOverflowPolicy::MultilineEllipsis)
							.Font(FAppStyle::Get().GetFontStyle("ContentBrowser.AssetTileViewNameFont"))
						]
					]
				]
			]
		];
}

TSharedRef<SWidget> SMetaHumanBodyTypeToolWidget::MakeThumbnail(FMetaHumanBodyTypeTileItem& InOutItem) const
{
	if (InOutItem.Thumbnail)
	{
		return SNew(SBox)
			.WidthOverride(BodyTypeThumbnailSize)
			.HeightOverride(BodyTypeThumbnailSize)
			[
				SNew(SImage)
				.Image(InOutItem.Thumbnail)
			];
	}

	// Reuse thumbnails across recycled rows to avoid registering and rendering them again.
	if (!InOutItem.AssetThumbnail.IsValid())
	{
		const FAssetData AssetData = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry"))
			.Get()
			.GetAssetByObjectPath(InOutItem.MeshPath);
		InOutItem.AssetThumbnail = MakeShared<FAssetThumbnail>(
			AssetData,
			static_cast<int32>(BodyTypeThumbnailSize),
			static_cast<int32>(BodyTypeThumbnailSize),
			ThumbnailPool);
	}

	FAssetThumbnailConfig ThumbnailConfig;
	ThumbnailConfig.ShowAssetColor = false;
	ThumbnailConfig.ThumbnailLabel = EThumbnailLabel::NoLabel;
	ThumbnailConfig.bAllowHintText = false;
	ThumbnailConfig.AllowAssetStatusThumbnailOverlay = false;

	return SNew(SBox)
		.WidthOverride(BodyTypeThumbnailSize)
		.HeightOverride(BodyTypeThumbnailSize)
		[
			InOutItem.AssetThumbnail->MakeThumbnailWidget(ThumbnailConfig)
		];
}

void SMetaHumanBodyTypeToolWidget::OnSelectionChanged(
	TSharedPtr<FMetaHumanBodyTypeTileItem> InItem,
	ESelectInfo::Type InSelectInfo)
{
	if (bUpdatingSelection || !InItem.IsValid() || InSelectInfo == ESelectInfo::Direct)
	{
		return;
	}

	if (UMetaHumanSkeletalMeshEditTool* Tool = ToolWeak.Get())
	{
		if (!Tool->SetFixedBodyMesh(InItem->Name))
		{
			RebuildItems();
		}
	}
}

#undef LOCTEXT_NAMESPACE
