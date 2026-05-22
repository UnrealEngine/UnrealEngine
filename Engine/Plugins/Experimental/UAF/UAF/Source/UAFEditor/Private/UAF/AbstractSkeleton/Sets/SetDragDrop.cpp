// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/AbstractSkeleton/Sets/SetDragDrop.h"

#include "Widgets/Text/SRichTextBlock.h"

#define LOCTEXT_NAMESPACE "UE::UAF::Editor::FSetDragDropOp"

namespace UE::UAF::Editor
{
	TSharedRef<FSetCollectionEditor_SetDragDropOp> FSetCollectionEditor_SetDragDropOp::New(TArray<FUAFSet>&& InSets)
	{
		TSharedRef<FSetCollectionEditor_SetDragDropOp> Operation = MakeShared<FSetCollectionEditor_SetDragDropOp>();
		Operation->Sets = InSets;

		Operation->Construct();

		return Operation;
	}

	void FSetCollectionEditor_SetDragDropOp::Construct()
	{
		FDecoratedDragDropOp::Construct();

		check(!Sets.IsEmpty());
		CachedSetsText = Sets.Num() == 1
			? FText::FromName(Sets[0].SetName)
			: FText::Format(LOCTEXT("MultipleSetsTooltip", "{0} and {1} more"), FText::FromName(Sets[0].SetName), FText::AsNumber(Sets.Num() - 1));
	}

	TSharedPtr<SWidget> FSetCollectionEditor_SetDragDropOp::GetDefaultDecorator() const
	{
		return SNew(SBorder)
			.Visibility(EVisibility::Visible)
			.BorderImage(FAppStyle::GetBrush("Menu.Background"))
			.Padding(FMargin(8.0f, 4.0f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(FMargin(2.0f))
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("ClassIcon.GroupActor"))
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.Padding(FMargin(2.0f))
				[
					SNew(SRichTextBlock)
					.DecoratorStyleSet(&FAppStyle::Get())
					.Text_Lambda([this]()
					{
						switch (Operation)
						{
						case EOperation::None:
							return CachedSetsText;
						case EOperation::Bind:
							return FText::Format(LOCTEXT("BindSet", "Bind <RichTextBlock.Bold>{0}</> to <RichTextBlock.Bold>{1}</>"), CachedSetsText, FText::FromName(OperationSetName));
						case EOperation::Reparent:
							return OperationSetName != NAME_None
								? FText::Format(LOCTEXT("ParentSet", "Parent <RichTextBlock.Bold>{0}</> to <RichTextBlock.Bold>{1}</>"), CachedSetsText, FText::FromName(OperationSetName))
								: FText::Format(LOCTEXT("Unparent", "Unparent <RichTextBlock.Bold>{0}</>"), CachedSetsText);
						}
						return FText::GetEmpty();
					})
				]
			];
	}

	void FSetCollectionEditor_SetDragDropOp::SetOperation(const EOperation InOperation, const FName InOperationSetName)
	{
		Operation = InOperation;
		OperationSetName = InOperationSetName;
	}
	
	void FSetCollectionEditor_SetDragDropOp::ClearOperation()
	{
		Operation = EOperation::None;
		OperationSetName = NAME_None;
	}

	const TArray<FUAFSet>& FSetCollectionEditor_SetDragDropOp::GetDraggedSets() const
	{
		return Sets;
	}

	TSharedRef<FSetBindingEditor_SetDragDropOp> FSetBindingEditor_SetDragDropOp::New(FUAFSetGuid SetGuid, FName SetName)
	{
		TSharedRef<FSetBindingEditor_SetDragDropOp> Operation = MakeShared<FSetBindingEditor_SetDragDropOp>();
		Operation->SetName = SetName;
		Operation->SetGuid = SetGuid;

		Operation->Construct();

		return Operation;
	}

	TSharedPtr<SWidget> FSetBindingEditor_SetDragDropOp::GetDefaultDecorator() const
	{
		return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		.Padding(FMargin(8.0f, 4.0f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(2.0f))
			[
				SNew(SImage)
				.Visibility_Lambda([this]()
					{
						return HoveredLabel != NAME_None ? EVisibility::Collapsed : EVisibility::Visible;
					})
				.Image(FAppStyle::Get().GetBrush("ClassIcon.GroupActor"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(2.0f))
			[
				SNew(STextBlock)
				.Visibility_Lambda([this]()
					{
						return HoveredLabel != NAME_None ? EVisibility::Collapsed : EVisibility::Visible;
					})
				.Text(FText::FromName(SetName))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(2.0f))
			[
				SNew(SImage)
				.Visibility_Lambda([this]()
					{
						return HoveredLabel == NAME_None ? EVisibility::Collapsed : EVisibility::Visible;
					})
				.Image(FAppStyle::Get().GetBrush("Icons.Link"))
				.ColorAndOpacity(FAppStyle::Get().GetSlateColor("Colors.AccentBlue"))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(FMargin(2.0f))
			[
				SNew(SRichTextBlock)
				.DecoratorStyleSet(&FAppStyle::Get())
				.Visibility_Lambda([this]()
					{
						return HoveredLabel == NAME_None ? EVisibility::Collapsed : EVisibility::Visible;
					})
				.Text_Lambda([this]()
					{
						return FText::Format(LOCTEXT("BindAttributesToSetTooltip_SingleSet", "Bind <RichTextBlock.Bold>{0}</> to <RichTextBlock.Bold>{1}</>"), FText::FromName(HoveredLabel), FText::FromName(SetName));
					})
			]
		];
	}
}

#undef LOCTEXT_NAMESPACE