// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDropTargetProvider.h"

#include "AssetRegistry/AssetData.h"
#include "AssetSelection.h"
#include "DragAndDrop/ActorDragDropOp.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "GameFramework/Actor.h"
#include "Input/DragAndDrop.h"
#include "Styling/AppStyle.h"
#include "Templates/Casts.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

TArray<FAssetData> FAssetDropTargetProvider::GetDroppedAssets(const TSharedPtr<FDragDropOperation>& Operation, bool& bOutRecognized) const
{
	bOutRecognized = false;

	TArray<FAssetData> DroppedAssets;
	if (!Operation)
	{
		return DroppedAssets;
	}

	if (Operation->IsOfType<FActorDragDropOp>())
	{
		// Handle actors being dragged
		TSharedPtr<FActorDragDropOp> ActorDragDrop = StaticCastSharedPtr<FActorDragDropOp>(Operation);

		for (TWeakObjectPtr<AActor> Actor : ActorDragDrop->Actors)
		{
			FAssetData DroppedActorAsset(Actor.Get());
			if (DroppedActorAsset.IsValid())
			{
				DroppedAssets.Emplace(Actor.Get());
			}
		}
	}
	else
	{
		// Handle assets being dragged
		DroppedAssets = AssetUtil::ExtractAssetDataFromDrag(Operation);
	}

	bOutRecognized = true;
	return DroppedAssets;
}

void FAssetDropTargetProvider::SetDropFailureTooltip(const TSharedPtr<FDragDropOperation>& Operation, const FText& FailureReason) const
{
	if (Operation.IsValid() && Operation->IsOfType<FDecoratedDragDropOp>())
	{
		TSharedPtr<FDecoratedDragDropOp> DragDropOp = StaticCastSharedPtr<FDecoratedDragDropOp>(Operation);
		if (DragDropOp.IsValid())
		{
			DragDropOp->SetToolTip(FailureReason, FAppStyle::GetBrush(TEXT("Graph.ConnectorFeedback.Error")));
		}
	}
}

void FAssetDropTargetProvider::ResetDropTooltip(const TSharedPtr<FDragDropOperation>& Operation) const
{
	if (Operation.IsValid() && Operation->IsOfType<FDecoratedDragDropOp>())
	{
		TSharedPtr<FDecoratedDragDropOp> DragDropOp = StaticCastSharedPtr<FDecoratedDragDropOp>(Operation);
		DragDropOp->ResetToDefaultToolTip();
	}
}
