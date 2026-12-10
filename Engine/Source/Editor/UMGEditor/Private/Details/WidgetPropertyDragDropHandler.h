// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "IDetailDragDropHandler.h"
#include "Input/DragAndDrop.h"

class IPropertyHandle;
class UWidget;
class UWidgetBlueprint;

/** Handler that lets a widget property row in the details panel be dragged (as an FWidgetPropertyDragDropOp); it never accepts drops */
class FWidgetPropertyDragDropHandler : public IDetailDragDropHandler
{
public:
	FWidgetPropertyDragDropHandler(UWidget* InWidget, TSharedPtr<IPropertyHandle> InPropertyHandle, UWidgetBlueprint* InWidgetBP);

	virtual TSharedPtr<FDragDropOperation> CreateDragDropOperation() const override;

	static int32 ComputeNewIndex(int32 OriginalIndex, int32 DropOntoIndex, EItemDropZone DropZone);

	virtual bool AcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const override;

	virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone) const override;

private:
	TSharedPtr<IPropertyHandle> PropertyHandle;
	TWeakObjectPtr<UWidget> OwnerWidget;
	TWeakObjectPtr<UWidgetBlueprint> WidgetBP;
};

