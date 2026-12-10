// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SAssetDropTarget.h"

#include "HAL/Platform.h"
#include "HAL/PlatformCrt.h"
#include "IAssetDropTargetProvider.h"
#include "Input/DragAndDrop.h"
#include "Templates/UnrealTemplate.h"

struct FGeometry;

#define LOCTEXT_NAMESPACE "EditorWidgets"

void SAssetDropTarget::Construct(const FArguments& InArgs )
{
	OnAssetsDropped = InArgs._OnAssetsDropped;
	OnAreAssetsAcceptableForDrop = InArgs._OnAreAssetsAcceptableForDrop;
	OnAreAssetsAcceptableForDropWithReason = InArgs._OnAreAssetsAcceptableForDropWithReason;
	bSupportsMultiDrop = InArgs._bSupportsMultiDrop;

	SDropTarget::Construct(
		SDropTarget::FArguments()
		.bOnlyRecognizeOnDragEnter(InArgs._bOnlyRecognizeOnDragEnter)
		.OnDropped(this, &SAssetDropTarget::OnDropped)
		[
			InArgs._Content.Widget
		]);
}

FReply SAssetDropTarget::OnDropped(const FGeometry& InGeometry, const FDragDropEvent& InDragDropEvent)
{
	if (OnAssetsDropped.IsBound())
	{
		bool bRecongnizedEvent = false;
		TArray<FAssetData> AssetDatas = GetDroppedAssets(InDragDropEvent.GetOperation(), bRecongnizedEvent);

		if (bRecongnizedEvent)
		{
			OnAssetsDropped.Execute(InDragDropEvent, AssetDatas);
			return FReply::Handled();
		}
	}

	return FReply::Unhandled();
}

bool SAssetDropTarget::OnAllowDrop(TSharedPtr<FDragDropOperation> DragDropOperation) const
{
	bool bRecongnizedEvent = false;
	TArray<FAssetData> AssetDatas = GetDroppedAssets(DragDropOperation, bRecongnizedEvent);

	if (bRecongnizedEvent)
	{
		// Check and see if its valid to drop this object
		if (OnAreAssetsAcceptableForDropWithReason.IsBound())
		{
			FText FailureReason;
			if (OnAreAssetsAcceptableForDropWithReason.Execute(AssetDatas, FailureReason))
			{
				return true;
			}
			else
			{
				if (IsDragOver() && !FailureReason.IsEmpty())
				{
					if (IAssetDropTargetProvider* Provider = IAssetDropTargetProvider::Get())
					{
						Provider->SetDropFailureTooltip(DragDropOperation, FailureReason);
					}
				}

				return false;
			}
		}
		else if (OnAreAssetsAcceptableForDrop.IsBound())
		{
			return OnAreAssetsAcceptableForDrop.Execute(AssetDatas);
		}
		else
		{
			// If no delegate is bound assume its always valid to drop this object
			return true;
		}
	}

	return false;
}

bool SAssetDropTarget::OnIsRecognized(TSharedPtr<FDragDropOperation> DragDropOperation) const
{
	bool bRecognizedEvent = false;
	GetDroppedAssets(DragDropOperation, bRecognizedEvent);

	return bRecognizedEvent;
}

void SAssetDropTarget::OnDragLeave(const FDragDropEvent& DragDropEvent)
{
	SDropTarget::OnDragLeave(DragDropEvent);

	TSharedPtr<FDragDropOperation> Operation = DragDropEvent.GetOperation();
	if (IAssetDropTargetProvider* Provider = IAssetDropTargetProvider::Get())
	{
		Provider->ResetDropTooltip(Operation);
	}
}

TArray<FAssetData> SAssetDropTarget::GetDroppedAssets(TSharedPtr<FDragDropOperation> DragDropOperation, bool& bOutRecognizedEvent) const
{
	bOutRecognizedEvent = false;

	TArray<FAssetData> DroppedAssets;
	if (!DragDropOperation)
	{
		return DroppedAssets;
	}

	IAssetDropTargetProvider* Provider = IAssetDropTargetProvider::Get();
	if (!Provider)
	{
		return DroppedAssets;
	}

	bool bRecognizedOp = false;
	DroppedAssets = Provider->GetDroppedAssets(DragDropOperation, bRecognizedOp);

	bOutRecognizedEvent = (bSupportsMultiDrop && (DroppedAssets.Num() > 0)) || (DroppedAssets.Num() == 1);
	return DroppedAssets;
}

#undef LOCTEXT_NAMESPACE
