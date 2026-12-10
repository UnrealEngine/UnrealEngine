// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"

namespace UE::PropertyInterface::Private
{
class FPropertyInterfaceDetails;

/** Provides information about the source row (single field) being dragged */
class FPropertyInterfaceFieldDragDropOp : public FDecoratedDragDropOp
{
public:
	DRAG_DROP_OPERATOR_TYPE(FPropertyInterfaceFieldDragDropOp, FDecoratedDragDropOp);

	FPropertyInterfaceFieldDragDropOp(TWeakPtr<FPropertyInterfaceDetails> InPropertyInterfaceDetails, const FName& InFieldName);

	void Init();

	void SetValidTarget(bool IsValidTarget);

	const TWeakPtr<FPropertyInterfaceDetails>& GetPropertyInterfaceDetails() const;
	const FName& GetFieldName() const;

private:
	TWeakPtr<FPropertyInterfaceDetails> PropertyInterfaceDetails;
	FName FieldName;
};

}