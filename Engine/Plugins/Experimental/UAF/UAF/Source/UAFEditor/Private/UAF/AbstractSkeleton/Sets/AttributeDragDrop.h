// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Animation/AnimData/AttributeIdentifier.h"

namespace UE::UAF::Editor
{
	class FSetBindingEditor_AttributesDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FSetBindingEditor_AttributesDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FSetBindingEditor_AttributesDragDropOp> New(TArray<FAnimationAttributeIdentifier>&& InAttributes);

		TSharedPtr<SWidget> GetDefaultDecorator() const override;

		void SetHoveredLabel(const FName InLabel)
		{
			HoveredLabel = InLabel;
		}
		
		TArray<FAnimationAttributeIdentifier> Attributes;
		
	private:
		FName HoveredLabel;
	};
}

