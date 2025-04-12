// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SMediaViewerDropTarget.h"

#include "AssetSelection.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Framework/Application/SlateApplication.h"
#include "IMediaViewerModule.h"
#include "Library/MediaViewerLibrary.h"
#include "Library/MediaViewerLibraryItem.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/MediaViewerDelegates.h"
#include "Widgets/MediaViewerLibraryItemDragDropOperation.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

#define LOCTEXT_NAMESPACE "SMediaViewerDropTarget"

namespace UE::MediaViewer::Private
{

void SMediaViewerDropTarget::PrivateRegisterAttributes(FSlateAttributeDescriptor::FInitializer&)
{
}

void SMediaViewerDropTarget::Construct(const FArguments& InArgs, const TSharedRef<FMediaViewerDelegates>& InDelegates)
{
	Delegates = InDelegates;
	Position = InArgs._Position;

	const EMediaImageViewerActivePosition ActiveViews = Delegates->GetActiveViews.Execute();
	
	const FText DropTargetMessageLower = LOCTEXT("DropTargetMessage", "Drop supported asset or library item here.");
	FText DropTargetMessageUpper = FText::GetEmpty();

	switch (ActiveViews)
	{
		default:
		case EMediaImageViewerActivePosition::None:
			break;

		case EMediaImageViewerActivePosition::First:
		case EMediaImageViewerActivePosition::Second:
			if (Position == EMediaImageViewerPosition::First)
			{
				DropTargetMessageUpper = LOCTEXT("DropTargetMessageReplaceImage", "Replace Image");
			}
			else if (Position == EMediaImageViewerPosition::Second)
			{
				DropTargetMessageUpper = LOCTEXT("DropTargetMessageAddSecond", "Add Second Image");
			}
			break;

		case EMediaImageViewerActivePosition::Both:
			if (Position == EMediaImageViewerPosition::First || Position == EMediaImageViewerPosition::Second)
			{
				DropTargetMessageUpper = LOCTEXT("DropTargetMessageReplaceImage", "Replace Image");
			}
			break;
	}

	TSharedRef<SVerticalBox> MessageBox = SNew(SVerticalBox);

	if (DropTargetMessageUpper.IsEmpty())
	{
		MessageBox->AddSlot()
			.FillHeight(1.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.Padding(5.f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
				.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
				.ShadowOffset(FVector2D(1.f, 1.f))
				.Visibility(this, &SMediaViewerDropTarget::GetDragDescriptionVisibility)
				.Text(DropTargetMessageLower)
			];
	}
	else
	{
		MessageBox->AddSlot()
			.FillHeight(1.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Bottom)
			.Padding(5.f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
				.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
				.ShadowOffset(FVector2D(1.f, 1.f))
				.Visibility(this, &SMediaViewerDropTarget::GetDragDescriptionVisibility)
				.Text(DropTargetMessageUpper)
			];

		MessageBox->AddSlot()
			.FillHeight(1.f)
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Top)
			.Padding(5.f)
			[
				SNew(STextBlock)
				.ColorAndOpacity(FStyleColors::Foreground.GetSpecifiedColor())
				.ShadowColorAndOpacity(FStyleColors::Panel.GetSpecifiedColor())
				.ShadowOffset(FVector2D(1.f, 1.f))
				.Visibility(this, &SMediaViewerDropTarget::GetDragDescriptionVisibility)
				.Text(DropTargetMessageLower)
			];
	}

	SDropTarget::Construct(
		SDropTarget::FArguments()
		.OnDropped(this, &SMediaViewerDropTarget::OnDropped)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				InArgs._Content.Widget
			]
			+ SOverlay::Slot()
			[
				MessageBox
			]
		]);
}

void SMediaViewerDropTarget::OnDragLeave(const FDragDropEvent& InDragDropEvent)
{
	TSharedPtr<FDragDropOperation> Operation = InDragDropEvent.GetOperation();

	if (Operation.IsValid() && Operation->IsOfType<FDecoratedDragDropOp>())
	{
		TSharedPtr<FDecoratedDragDropOp> DragDropOp = StaticCastSharedPtr<FDecoratedDragDropOp>(Operation);
		DragDropOp->ResetToDefaultToolTip();
	}
}

TArray<FAssetData> SMediaViewerDropTarget::GetAssetsWithImageViewer(TConstArrayView<FAssetData> InAssets)
{
	IMediaViewerModule& MediaViewerModule = IMediaViewerModule::Get();

	TArray<FAssetData> ValidAssets;

	for (const FAssetData& AssetData : InAssets)
	{
		if (MediaViewerModule.HasFactoryFor(AssetData))
		{
			ValidAssets.Add(AssetData);
		}
	}

	return ValidAssets;
}

EVisibility SMediaViewerDropTarget::GetDragDescriptionVisibility() const
{
	return FSlateApplication::Get().IsDragDropping()
		? EVisibility::HitTestInvisible
		: EVisibility::Collapsed;
}

FReply SMediaViewerDropTarget::OnDropped(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
{
	TSharedPtr<FDragDropOperation> DragDropOp = InDragDropEvent.GetOperation();

	if (!DragDropOp.IsValid())
	{
		return FReply::Handled();
	}

	if (DragDropOp->IsOfType<FMediaViewerLibraryItemDragDropOperation>())
	{
		HandleDroppedMediaViewerOp(*StaticCastSharedPtr<FMediaViewerLibraryItemDragDropOperation>(DragDropOp));
		return FReply::Handled();
	}

	TArray<FAssetData> DroppedAssets = AssetUtil::ExtractAssetDataFromDrag(DragDropOp);

	if (!DroppedAssets.IsEmpty())
	{
		HandleDroppedAssets(DroppedAssets);
	}

	return FReply::Handled();
}

void SMediaViewerDropTarget::HandleDroppedMediaViewerOp(const FMediaViewerLibraryItemDragDropOperation& InMediaViewerOp)
{
	TSharedRef<FMediaViewerLibrary> Library = Delegates->GetLibrary.Execute();

	if (TSharedPtr<FMediaViewerLibraryItem> LibraryItem = Library->GetItem(InMediaViewerOp.GetGroupItem().ItemId))
	{
		if (TSharedPtr<FMediaImageViewer> ImageViewer = LibraryItem->CreateImageViewer())
		{
			Delegates->SetImageViewer.Execute(Position, ImageViewer.ToSharedRef());
		}
	}
}

void SMediaViewerDropTarget::HandleDroppedAssets(const TArrayView<FAssetData> InDroppedAssets)
{
	IMediaViewerModule& MediaViewerModule = IMediaViewerModule::Get();

	const TArray<FAssetData> ValidAssets = GetAssetsWithImageViewer(InDroppedAssets);
	TArray<TSharedRef<FMediaImageViewer>> ImageViewers;

	for (const FAssetData& AssetData : ValidAssets)
	{
		if (TSharedPtr<FMediaViewerLibraryItem> LibraryItem = MediaViewerModule.CreateLibraryItem(AssetData))
		{
			if (TSharedPtr<FMediaImageViewer> ImageViewer = LibraryItem->CreateImageViewer())
			{
				ImageViewers.Add(ImageViewer.ToSharedRef());

				if (ImageViewers.Num() == static_cast<int32>(EMediaImageViewerPosition::COUNT))
				{
					break;
				}
			}
		}
	}

	if (ImageViewers.Num() > 1)
	{
		for (int32 Index = 0; Index < static_cast<int32>(EMediaImageViewerPosition::COUNT); ++Index)
		{
			Delegates->SetImageViewer.Execute(static_cast<EMediaImageViewerPosition>(Index), ImageViewers[Index]);
		}
	}
	else if (ImageViewers.Num() == 1)
	{
		Delegates->SetImageViewer.Execute(Position, ImageViewers[0]);
	}
}

bool SMediaViewerDropTarget::OnAllowDrop(TSharedPtr<FDragDropOperation> InDragDropOperation) const
{
	if (!InDragDropOperation.IsValid())
	{
		return false;
	}

	if (InDragDropOperation->IsOfType<FMediaViewerLibraryItemDragDropOperation>())
	{
		TSharedPtr<FMediaViewerLibraryItemDragDropOperation> LibraryItemDragDropOp = StaticCastSharedPtr<FMediaViewerLibraryItemDragDropOperation>(InDragDropOperation);

		if (!Delegates->GetLibrary.Execute()->GetItem(LibraryItemDragDropOp->GetGroupItem().ItemId).IsValid())
		{
			if (IsDragOver())
			{
				LibraryItemDragDropOp->SetToolTip(LOCTEXT("InvalidItem", "Invalid Library Item"), FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.Error")));
			}

			return false;
		}

		return true;
	}

	const TArray<FAssetData> DroppedAssets = AssetUtil::ExtractAssetDataFromDrag(InDragDropOperation);
	const TArray<FAssetData> ValidAssets = GetAssetsWithImageViewer(DroppedAssets);

	if (ValidAssets.IsEmpty())
	{
		if (InDragDropOperation->IsOfType<FDecoratedDragDropOp>())
		{
			TSharedPtr<FDecoratedDragDropOp> DecoratedDragDropOp = StaticCastSharedPtr<FDecoratedDragDropOp>(InDragDropOperation);
			DecoratedDragDropOp->SetToolTip(LOCTEXT("NotSupported", "Not Supported"), FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.Error")));
		}

		return false;
	}

	return true;
}

bool SMediaViewerDropTarget::OnIsRecognized(TSharedPtr<FDragDropOperation> InDragDropOperation) const
{
	if (!InDragDropOperation.IsValid())
	{
		return false;
	}

	if (InDragDropOperation->IsOfType<FMediaViewerLibraryItemDragDropOperation>())
	{
		return true;
	}

	const TArray<FAssetData> DroppedAssets = AssetUtil::ExtractAssetDataFromDrag(InDragDropOperation);

	return !DroppedAssets.IsEmpty();
}

}

#undef LOCTEXT_NAMESPACE
