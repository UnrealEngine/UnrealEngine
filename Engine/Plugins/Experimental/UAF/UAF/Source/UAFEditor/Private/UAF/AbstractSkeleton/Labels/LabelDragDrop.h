// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "UAF/AbstractSkeleton/LabelReference.h"

namespace UE::UAF::Editor
{
	class FLabelDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FLabelDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FLabelDragDropOp> New(FUAFLabelReference InLabel)
		{
			TSharedRef<FLabelDragDropOp> Operation = MakeShared<FLabelDragDropOp>();
			Operation->Label = InLabel;

			Operation->Construct();

			return Operation;
		}

		TSharedPtr<SWidget> GetDefaultDecorator() const override
		{
			return SNew(SBorder)
				.Visibility(EVisibility::Visible)
				.BorderImage(FAppStyle::GetBrush("Menu.Background"))
				[
					SNew(STextBlock)
						.Text(FText::FromName(Label.FindName()))
				];
		}

		FUAFLabelReference Label;
	};
}