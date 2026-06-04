// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DragAndDrop/DecoratedDragDropOp.h"
#include "UAF/AbstractSkeleton/LabelReference.h"
#include "UAFStyle.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/SRichTextBlock.h"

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
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			.Padding(FMargin(8.0f, 4.0f))
			[
				SNew(SWidgetSwitcher)
				.WidgetIndex_Lambda([this]()
				{
					return DropActionDescription.IsSet() ? 1 : 0;
				})
				+ SWidgetSwitcher::Slot()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(FMargin(2.0f))
					[
						SNew(SImage)
						.Image(FUAFStyle::Get().GetBrush("AbstractSkeleton.Label"))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(FMargin(2.0f))
					[
						SNew(STextBlock)
						.Text(FText::FromName(Label.FindName()))
					]
				]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(FMargin(2.0f))
					[
						SNew(SImage)
						.Image_Lambda([this]()
						{
							return DropActionDescription->Icon;
						})
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(FMargin(2.0f))
					[
						SNew(SRichTextBlock)
						.DecoratorStyleSet(&FAppStyle::Get())
						.Text_Lambda([this]()
						{
							return DropActionDescription.IsSet() ? DropActionDescription->Description : FText::GetEmpty();
						})
					]
				]
			];
		}
		
		struct FDropActionDescription
		{
			const FSlateBrush* Icon = nullptr;
			FText Description;
		};

		void SetDropActionDescription(FDropActionDescription InDropActionDescription)
		{
			DropActionDescription = InDropActionDescription;
		}

		void ClearDropActionDescription()
		{
			DropActionDescription.Reset();
		}

		FUAFLabelReference Label;
		TOptional<FDropActionDescription> DropActionDescription;
	};
}