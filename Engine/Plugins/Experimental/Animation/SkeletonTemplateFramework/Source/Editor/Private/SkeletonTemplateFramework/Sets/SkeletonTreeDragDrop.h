// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "SSetSkeletonTree.h"
#include "DragAndDrop/DecoratedDragDropOp.h"

namespace UE::Anim::SkelTemplates::Sets
{
	class FSkeletonTreeDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FSkeletonTreeDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FSkeletonTreeDragDropOp> New(TSharedPtr<SSetsSkeletonTree::FTreeItem> InItem)
		{
			TSharedRef<FSkeletonTreeDragDropOp> Operation = MakeShared<FSkeletonTreeDragDropOp>();
			Operation->Item = InItem;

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
						.Text(FText::FromName(Item->BoneName))
				];
		}

		TSharedPtr<SSetsSkeletonTree::FTreeItem> Item;
	};
}