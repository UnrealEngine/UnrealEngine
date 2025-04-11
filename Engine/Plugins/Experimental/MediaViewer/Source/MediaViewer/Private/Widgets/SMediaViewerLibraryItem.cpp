// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMediaViewerLibraryItem.h"

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DetailLayoutBuilder.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "IMediaViewerModule.h"
#include "Library/MediaViewerLibrary.h"
#include "Library/MediaViewerLibraryGroup.h"
#include "Library/MediaViewerLibraryItem.h"
#include "MediaViewer.h"
#include "MediaViewerStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/MediaViewerLibraryItemDragDropOperation.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMediaViewerLibraryItem"

namespace UE::MediaViewer::Private
{

SMediaViewerLibraryItem::SMediaViewerLibraryItem()
{
}

void SMediaViewerLibraryItem::PrivateRegisterAttributes(FSlateAttributeDescriptor::FInitializer&)
{
}

void SMediaViewerLibraryItem::Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwningTable, 
	const TSharedRef<FMediaViewerLibrary>& InLibrary, const IMediaViewerLibrary::FGroupItem& InGroupItem)
{
	LibraryWeak = InLibrary;
	GroupItem = InGroupItem;

	TSharedPtr<FMediaViewerLibraryGroup> Group = InLibrary->GetGroup(GroupItem.GroupId);
	TSharedPtr<FMediaViewerLibraryItem> Item = InLibrary->GetItem(InGroupItem.ItemId);

	SetCursor(EMouseCursor::Hand);

	ThumbnailBrush = Item->CreateThumbnail();

	TSharedRef<SHorizontalBox> Details = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 5.f, 0.f)
		[
			SNew(STextBlock)
				.Text(Item->GetItemTypeDisplayName())
				.Font(IDetailLayoutBuilder::GetDetailFont())
		];

	if (!Item->IsTransient())
	{
		Details->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Save"))
				.DesiredSizeOverride(FVector2D(12.f))
				.ToolTipText(LOCTEXT("NotTransientToolTip", "Saved between sessions."))
			];
	}

	TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(0.f, 5.f, 0.f, 5.f)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
			.Image(ThumbnailBrush.IsValid() ? ThumbnailBrush.Get() : nullptr)
			.DesiredSizeOverride(FVector2D(24.f))
		] 
		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.Padding(3.f, 5.f, 0.f, 5.f)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Item->Name)
				.ToolTipText(Item->ToolTip)
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			[
				Details
			]
		];

	const FButtonStyle& ButtonStyle = FMediaViewerStyle::Get().GetWidgetStyle<FButtonStyle>("LibraryButtonStyle");

	Box->AddSlot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(3.f, 5.f, 0.f, 5.f)
		[
			SNew(SButton)
			.ContentPadding(5.f)
			.OnClicked(this, &SMediaViewerLibraryItem::OnUseButtonClicked, EMediaImageViewerPosition::First)
			.ButtonStyle(&ButtonStyle)
			[
				SNew(STextBlock)
				.Text(INVTEXT("A"))
				.ToolTipText(LOCTEXT("SetA", "Set as A image."))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		];

	Box->AddSlot()
		.AutoWidth()
		.Padding(3.f, 5.f, 3.f, 5.f)
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ContentPadding(5.f)
			.OnClicked(this, &SMediaViewerLibraryItem::OnUseButtonClicked, EMediaImageViewerPosition::Second)
			.ButtonStyle(&ButtonStyle)
			[
				SNew(STextBlock)
				.Text(INVTEXT("B"))
				.ToolTipText(LOCTEXT("SetB", "Set as B image."))
				.Font(IDetailLayoutBuilder::GetDetailFont())
			]
		];

	if (InLibrary->CanRemoveItemFromGroup(InGroupItem))
	{
		Box->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.f, 5.f, 3.f, 5.f)
			[
				SNew(SButton)
				.ContentPadding(FMargin(3.f, 5.f, 3.f, 6.f))
				.OnClicked(this, &SMediaViewerLibraryItem::OnRemoveButtonClicked)
				.ButtonStyle(&ButtonStyle)
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
					.ToolTipText(LOCTEXT("RemoveImage", "Remove this from the Library."))
					.DesiredSizeOverride(FVector2D(12))
				]
			];
	}

	TSharedRef<SOverlay> Overlay = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SColorBlock)
			.Color(FStyleColors::Panel.GetSpecifiedColor())
			.Visibility(this, &SMediaViewerLibraryItem::GetHoverVisibility)
		]
		+ SOverlay::Slot()
		.Padding(0.f, 0.f, 2.f, 0.f)
		[
			Box
		];

	FSuperType::Construct(
		FSuperType::FArguments()
			.OnDragDetected(this, &SMediaViewerLibraryItem::OnDragDetected)
			.ShowWires(false)
			.ShowSelection(false)
			.Content()[Overlay],
		InOwningTable
	);
}

FReply SMediaViewerLibraryItem::OnUseButtonClicked(EMediaImageViewerPosition InPosition)
{
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	if (!Library.IsValid())
	{
		return FReply::Handled();
	}

	TSharedPtr<FMediaViewerLibraryItem> Item = Library->GetItem(GroupItem.ItemId);

	if (!Item.IsValid())
	{
		return FReply::Handled();
	}

	TSharedPtr<FMediaImageViewer> ImageViewer = Item->CreateImageViewer();
	
	if (!ImageViewer.IsValid())
	{
		return FReply::Handled();
	}

	IMediaViewerModule& Module = IMediaViewerModule::Get();
	Module.SetImage(InPosition, ImageViewer.ToSharedRef());

	return FReply::Handled();
}

EVisibility SMediaViewerLibraryItem::GetHoverVisibility() const
{
	if (IsHovered())
	{
		return EVisibility::Visible;
	}

	return EVisibility::Hidden;
}

FReply SMediaViewerLibraryItem::OnRemoveButtonClicked()
{
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	if (!Library.IsValid())
	{
		return FReply::Handled();
	}

	TSharedPtr<FMediaViewerLibraryItem> Item = Library->GetItem(GroupItem.ItemId);

	if (!Item.IsValid())
	{
		return FReply::Handled();
	}

	Library->RemoveItemFromGroup(GroupItem);

	return FReply::Handled();
}

FReply SMediaViewerLibraryItem::OnDragDetected(const FGeometry& InMyGeometry, const FPointerEvent& InPointerEvent)
{
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	if (!Library.IsValid())
	{
		return FReply::Handled();
	}

	return FReply::Handled().BeginDragDrop(MakeShared<FMediaViewerLibraryItemDragDropOperation>(
		Library.ToSharedRef(),
		GroupItem
	));
}

bool SMediaViewerLibraryItem::CanAcceptLibraryItem(const IMediaViewerLibrary::FGroupItem& InDraggedGroupItem) const
{
	if (InDraggedGroupItem.ItemId == GroupItem.ItemId)
	{
		return false;
	}

	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	if (!Library.IsValid())
	{
		return false;
	}

	if (!Library->CanDragDropGroup(GroupItem.GroupId))
	{
		return false;
	}

	if (!Library->CanDragDropGroup(InDraggedGroupItem.GroupId))
	{
		return false;
	}

	TSharedPtr<FMediaViewerLibraryItem> DraggedItem = Library->GetItem(InDraggedGroupItem.ItemId);

	if (!DraggedItem.IsValid())
	{
		return false;
	}

	TSharedPtr<FMediaViewerLibraryGroup> MyGroup = Library->GetGroup(GroupItem.GroupId);

	if (!MyGroup.IsValid())
	{
		return false;
	}

	return MyGroup->ContainsItem(GroupItem.ItemId);
}

void SMediaViewerLibraryItem::OnLibraryItemDropped(const IMediaViewerLibrary::FGroupItem& InDroppedGroupItem) const
{
	if (!CanAcceptLibraryItem(InDroppedGroupItem))
	{
		return;
	}

	// Validated by CanAcceptLibraryItem
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();
	TSharedPtr<FMediaViewerLibraryGroup> MyGroup = Library->GetGroup(GroupItem.GroupId);
	const int32 MyGroupIndex = MyGroup->FindItemIndex(GroupItem.ItemId);

	if (InDroppedGroupItem.GroupId == GroupItem.GroupId)
	{
		Library->MoveItemWithinGroup(
			InDroppedGroupItem,
			ItemDropZone.Get(EItemDropZone::OntoItem) == EItemDropZone::AboveItem
				? MyGroupIndex
				: MyGroupIndex + 1
		);
	}
	else
	{
		Library->MoveItemToGroup(
			InDroppedGroupItem,
			GroupItem.GroupId,
			ItemDropZone.Get(EItemDropZone::OntoItem) == EItemDropZone::AboveItem
				? MyGroupIndex
				: MyGroupIndex + 1
		);
	}
}

void SMediaViewerLibraryItem::OnDragEnter(const FGeometry& InMyGeometry, const FDragDropEvent& InEvent)
{
	FSuperType::OnDragEnter(InMyGeometry, InEvent);

	if (TSharedPtr<FMediaViewerLibraryItemDragDropOperation> ItemDragDrop = InEvent.GetOperationAs<FMediaViewerLibraryItemDragDropOperation>())
	{
		if (!CanAcceptLibraryItem(ItemDragDrop->GetGroupItem()))
		{
			return;
		}
	}
	else if (TSharedPtr<FAssetDragDropOp> AssetDragDrop = InEvent.GetOperationAs<FAssetDragDropOp>())
	{
		if (!CanAcceptAssets(AssetDragDrop->GetAssets()))
		{
			return;
		}
	}
	else
	{
		return;
	}

	const float Top = GetTickSpaceGeometry().AbsolutePosition.Y;
	const float Bottom = Top + GetTickSpaceGeometry().GetAbsoluteSize().Y;
	const float Mouse = InEvent.GetScreenSpacePosition().Y;

	if (Mouse > Top && Mouse < Bottom)
	{
		if (Mouse < (Top + 5))
		{
			ItemDropZone = EItemDropZone::AboveItem;
		}
		else if (Mouse > (Bottom - 5))
		{
			ItemDropZone = EItemDropZone::BelowItem;
		}
		else
		{
			ItemDropZone = EItemDropZone::OntoItem;
		}
	}
}

FReply SMediaViewerLibraryItem::OnDrop(const FGeometry& InMyGeometry, const FDragDropEvent& InEvent)
{
	TSharedPtr<FAssetDragDropOp> AssetDragDrop = InEvent.GetOperationAs<FAssetDragDropOp>();

	if (TSharedPtr<FMediaViewerLibraryItemDragDropOperation> ItemDragDrop = InEvent.GetOperationAs<FMediaViewerLibraryItemDragDropOperation>())
	{
		OnLibraryItemDropped(ItemDragDrop->GetGroupItem());
	}
	else if (AssetDragDrop.IsValid())
	{
		OnAssetsDropped(AssetDragDrop->GetAssets());
	}

	ItemDropZone = TOptional<EItemDropZone>();

	return FReply::Handled();
}

bool SMediaViewerLibraryItem::CanAcceptAssets(TConstArrayView<FAssetData> InAssetData) const
{
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	if (!Library.IsValid())
	{
		return false;
	}

	IMediaViewerModule& Module = IMediaViewerModule::Get();

	for (const FAssetData& AssetData : InAssetData)
	{
		TSharedPtr<FMediaViewerLibraryItem> NewItem = Module.CreateLibraryItem(AssetData);

		if (!NewItem.IsValid())
		{
			continue;
		}

		if (Library->FindItemByValue(NewItem->GetItemType(), NewItem->GetStringValue()))
		{
			continue;
		}

		return true;
	}

	return false;
}

void SMediaViewerLibraryItem::OnAssetsDropped(TConstArrayView<FAssetData> InAssetData)
{
	// Already verified at this point
	TSharedPtr<FMediaViewerLibrary> Library = LibraryWeak.Pin();

	TSharedPtr<FMediaViewerLibraryGroup> Group = Library->GetGroup(GroupItem.GroupId);

	if (!Group.IsValid())
	{
		return;
	}

	const int32 ItemIndex = Group->FindItemIndex(GroupItem.ItemId);

	if (ItemIndex == INDEX_NONE)
	{
		return;
	}
	
	IMediaViewerModule& Module = IMediaViewerModule::Get();	
	const EItemDropZone DropZone = ItemDropZone.Get(EItemDropZone::OntoItem);

	for (int32 Index = InAssetData.Num() - 1; Index >= 0; --Index)
	{
		if (TSharedPtr<FMediaViewerLibraryItem> NewItem = Module.CreateLibraryItem(InAssetData[Index]))
		{
			if (!Library->FindItemByValue(NewItem->GetItemType(), NewItem->GetStringValue()).IsValid())
			{
				Library->AddItemToGroup(
					NewItem.ToSharedRef(),
					GroupItem.GroupId,
					DropZone == EItemDropZone::AboveItem
						? ItemIndex
						: ItemIndex + 1
				);
			}
		}
	}
}

} // UE::MediaViewer::Private

#undef LOCTEXT_NAMESPACE
