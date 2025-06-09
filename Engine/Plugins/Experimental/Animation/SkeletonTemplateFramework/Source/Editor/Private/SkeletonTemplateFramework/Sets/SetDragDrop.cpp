// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/Sets/SetDragDrop.h"

namespace UE::Anim::SkelTemplates::Sets
{
	TSharedRef<FSetDragDropOp> FSetDragDropOp::New(SSetBinding::FTreeItem_Set* InItem)
	{
		TSharedRef<FSetDragDropOp> Operation = MakeShared<FSetDragDropOp>();
		Operation->Item = InItem;

		Operation->Construct();

		return Operation;
	}

	TSharedPtr<SWidget> FSetDragDropOp::GetDefaultDecorator() const
	{
		return SNew(SBorder)
			.Visibility(EVisibility::Visible)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			[
				SNew(STextBlock)
					.Text(FText::FromName(Item->Name))
			];
	}
}