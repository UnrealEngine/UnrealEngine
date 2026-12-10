// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IDetailDragDropHandler.h"
#include "Input/DragAndDrop.h"

namespace UE::PropertyInterface::Private
{
class FPropertyInterfaceDetails;

/** Handles drag-and-drop (as both source and target) for a single field's widget row */
class FPropertyInterfaceFieldDragDropHandler : public IDetailDragDropHandler
{
public:
	FPropertyInterfaceFieldDragDropHandler(TWeakPtr<FPropertyInterfaceDetails> InPropertyInterfaceDetails, const FName& InFieldName);

	virtual TSharedPtr<FDragDropOperation> CreateDragDropOperation() const override;

	virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const override;

	virtual bool AcceptDrop(const FDragDropEvent& DragDropSource, EItemDropZone DropZone) const override;

private:
	TWeakPtr<FPropertyInterfaceDetails> PropertyInterfaceDetails;
	FName FieldName;
};

}