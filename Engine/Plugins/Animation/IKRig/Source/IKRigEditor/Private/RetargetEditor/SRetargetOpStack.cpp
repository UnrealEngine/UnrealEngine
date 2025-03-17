// Copyright Epic Games, Inc. All Rights Reserved.

#include "RetargetEditor/SRetargetOpStack.h"

#include "UObject/UObjectIterator.h"
#include "SPositiveActionButton.h"
#include "RetargetEditor/IKRetargetEditorController.h"
#include "Retargeter/IKRetargetOps.h"
#include "RigEditor/IKRigEditorStyle.h"

#define LOCTEXT_NAMESPACE "SRetargetOpStack"

TSharedRef<ITableRow> FRetargetOpStackElement::MakeListRowWidget(
	const TSharedRef<STableViewBase>& InOwnerTable,
	TSharedRef<FRetargetOpStackElement> InStackElement,
	TSharedPtr<SRetargetOpStack> InOpStackWidget)
{
	return SNew(SRetargetOpStackItem, InOwnerTable, InStackElement, InOpStackWidget);
}

void SRetargetOpStackItem::Construct(
	const FArguments& InArgs,
	const TSharedRef<STableViewBase>& OwnerTable,
	TSharedRef<FRetargetOpStackElement> InStackElement,
	TSharedPtr<SRetargetOpStack> InOpStackWidget)
{
	StackElement = InStackElement;
	OpStackWidget = InOpStackWidget;
	
	STableRow<TSharedPtr<FRetargetOpStackElement>>::Construct(
        STableRow<TSharedPtr<FRetargetOpStackElement>>::FArguments()
        .OnDragDetected(InOpStackWidget.Get(), &SRetargetOpStack::OnDragDetected)
        .OnCanAcceptDrop(InOpStackWidget.Get(), &SRetargetOpStack::OnCanAcceptDrop)
        .OnAcceptDrop(InOpStackWidget.Get(), &SRetargetOpStack::OnAcceptDrop)
        .Content()
        [
            SNew(SHorizontalBox)
            + SHorizontalBox::Slot()
            .AutoWidth()
            .HAlign(HAlign_Left)
            .Padding(3)
            [
            	SNew(SHorizontalBox)
	            + SHorizontalBox::Slot()
	            .MaxWidth(18)
				.FillWidth(1.0)
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
	            [
	                SNew(SImage)
	                .Image(FIKRigEditorStyle::Get().GetBrush("IKRig.DragSolver"))
	            ]

	            + SHorizontalBox::Slot()
	            .AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.Padding(3.0f, 1.0f)
				[
					SNew(SCheckBox)
					.IsChecked_Lambda([InOpStackWidget, InStackElement]() -> ECheckBoxState
					{
						bool bEnabled = true;
						if (InOpStackWidget.IsValid() &&
							InOpStackWidget->EditorController.IsValid() &&
							InOpStackWidget->EditorController.Pin().IsValid())
						{
							const TObjectPtr<UIKRetargeterController> AssetController = InOpStackWidget->EditorController.Pin()->AssetController;
							bEnabled = AssetController->GetRetargetOpEnabled(InStackElement->IndexInStack);
						}
						return bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
					})
					.OnCheckStateChanged_Lambda([InOpStackWidget, InStackElement](ECheckBoxState InCheckBoxState)
					{
						if (InOpStackWidget.IsValid() &&
							InOpStackWidget->EditorController.IsValid() &&
							InOpStackWidget->EditorController.Pin().IsValid())
						{
							const bool bIsChecked = InCheckBoxState == ECheckBoxState::Checked;
							InOpStackWidget->EditorController.Pin()->AssetController->SetRetargetOpEnabled(InStackElement->IndexInStack, bIsChecked);
							InOpStackWidget->EditorController.Pin()->ReinitializeRetargeterNoUIRefresh();
						}
					})
				]
	     
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.Padding(3.0f, 1.0f)
	            [
					SNew(STextBlock)
					.Text(InStackElement->DisplayName)
					.IsEnabled_Lambda([this]()
					{
						return IsOpEnabled();
					})
					.TextStyle(FAppStyle::Get(), "NormalText.Important")
	            ]

	            + SHorizontalBox::Slot()
	            .AutoWidth()
				.HAlign(HAlign_Left)
				.VAlign(VAlign_Center)
				.Padding(3.0f, 1.0f)
				[
					SNew(STextBlock)
					.Text_Lambda([this]()
					{
						FText Message;
						GetWarningMessage(Message);
						return Message;
					})
					.TextStyle(FAppStyle::Get(), "NormalText.Subdued")
				]
            ]

			+ SHorizontalBox::Slot()
			.FillWidth(1)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			.Padding(3)
			[
				SNew(SButton)
				.ToolTipText(LOCTEXT("DeleteOp", "Delete retarget op and remove from stack."))
				.OnClicked_Lambda([InOpStackWidget, InStackElement]() -> FReply
				{
					InOpStackWidget.Get()->DeleteRetargetOp(InStackElement);
					return FReply::Handled();
				})
				.Content()
				[
					SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Delete"))
					.ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
        ], OwnerTable);	
}

bool SRetargetOpStackItem::GetWarningMessage(FText& Message) const
{
	const FIKRetargetProcessor* Processor = OpStackWidget.Pin()->EditorController.Pin()->GetRetargetProcessor();
	if (!(Processor && Processor->IsInitialized()))
	{
		return false;
	}

	const TArray<FInstancedStruct>& RetargetOps = Processor->GetRetargetOps();
	const int32 OpIndex = StackElement.Pin()->IndexInStack;
	if (RetargetOps.IsValidIndex(OpIndex))
	{
		const FIKRetargetOpBase* Op = RetargetOps[OpIndex].GetPtr<FIKRetargetOpBase>();
		Message = Op->GetWarningMessage();
		return true;
	}
	
	return false;
}

bool SRetargetOpStackItem::IsOpEnabled() const
{
	if (const FIKRetargetOpBase* Op = GetRetargetOp())
	{
		return Op->IsEnabled();
	}
	
	return false;
}

FIKRetargetOpBase* SRetargetOpStackItem::GetRetargetOp() const
{
	if (!(StackElement.IsValid() && OpStackWidget.IsValid()))
	{
		return nullptr;
	}
	if (!OpStackWidget.Pin()->EditorController.IsValid())
	{
		return nullptr;
	}
	const int32 OpIndex = StackElement.Pin()->IndexInStack;
	return OpStackWidget.Pin()->EditorController.Pin()->AssetController->GetRetargetOpAtIndex(OpIndex);
}

void SRetargetOpStack::Construct(
	const FArguments& InArgs,
	const TWeakPtr<FIKRetargetEditorController>& InEditorController)
{
	EditorController = InEditorController;
	EditorController.Pin()->SetOpStackView(SharedThis(this));
	
	CommandList = MakeShared<FUICommandList>();

	ChildSlot
	[
		SNew(SVerticalBox)
		+SVerticalBox::Slot()
		.AutoHeight()
		.VAlign(VAlign_Top)
		.Padding(0.0f)
		[
			SNew(SBorder)
			.Padding(0.0f)
			.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
			.BorderBackgroundColor(FLinearColor(0.6f, 0.6f, 0.6f, 1.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				.VAlign(VAlign_Top)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.VAlign(VAlign_Center)
					.HAlign(HAlign_Left)
					.FillWidth(1.f)
					.Padding(3.0f, 1.0f)
					[
						SNew(SPositiveActionButton)
						.Icon(FAppStyle::Get().GetBrush("Icons.Plus"))
						.Text(LOCTEXT("AddNewRetargetOpLabel", "Add New Retarget Op"))
						.ToolTipText(LOCTEXT("AddNewToolTip", "Add a new operation to run as part of the retargeter."))
						.IsEnabled(this, &SRetargetOpStack::IsAddOpEnabled)
						.OnGetMenuContent(this, &SRetargetOpStack::CreateAddNewMenuWidget)
					]
				]
			]
		]

		+SVerticalBox::Slot()
		.Padding(0.0f)
		[
			SAssignNew( ListView, SOpStackViewListType )
			.SelectionMode(ESelectionMode::Single)
			.IsEnabled(this, &SRetargetOpStack::IsAddOpEnabled)
			.ListItemsSource( &ListViewItems )
			.OnGenerateRow( this, &SRetargetOpStack::MakeListRowWidget )
			.OnSelectionChanged(this, &SRetargetOpStack::OnSelectionChanged)
		]
	];

	RefreshStackView();
}

int32 SRetargetOpStack::GetSelectedItemIndex() const
{
	if (!ListView.IsValid())
	{
		return INDEX_NONE;
	}
	
	const TArray<TSharedPtr<FRetargetOpStackElement>>& SelectedItems = ListView.Get()->GetSelectedItems();
	if (SelectedItems.IsEmpty())
	{
		return INDEX_NONE;
	}

	return SelectedItems[0]->IndexInStack;
}

TSharedRef<SWidget> SRetargetOpStack::CreateAddNewMenuWidget()
{
	constexpr bool bCloseMenuAfterSelection = true;
	FMenuBuilder MenuBuilder(bCloseMenuAfterSelection, nullptr);

	MenuBuilder.BeginSection("AddNewRetargetOp", LOCTEXT("AddOperations", "Add New Retarget Op"));

	// add menu option to create each retarget op type
	const UStruct* BaseStruct = FIKRetargetOpBase::StaticStruct();
	for (TObjectIterator<UStruct> StructIt; StructIt; ++StructIt)
	{
		UStruct* Struct = *StructIt;
		if (!Struct->IsChildOf(BaseStruct) || Struct == BaseStruct)
		{
			continue;
		}

		if (UScriptStruct* ScriptStruct = Cast<UScriptStruct>(Struct))
		{
			// try to get the "nice name" from metadata
			FString TypeName = ScriptStruct->GetMetaData(TEXT("DisplayName"));
		
			// if no "DisplayName" metadata is found, fall back to the struct name
			if (TypeName.IsEmpty())
			{
				TypeName = ScriptStruct->GetName();
			}

			FUIAction Action = FUIAction(FExecuteAction::CreateSP(this, &SRetargetOpStack::AddNewRetargetOp, ScriptStruct));
			MenuBuilder.AddMenuEntry(FText::FromString(TypeName), FText::GetEmpty(), FSlateIcon(), Action);
		}
	}
	
	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

bool SRetargetOpStack::IsAddOpEnabled() const
{
	if (!EditorController.IsValid())
	{
		return false; 
	}

	if (const FIKRetargetProcessor* Processor = EditorController.Pin()->GetRetargetProcessor())
	{
		return Processor->IsInitialized();
	}
	
	return false;
}

void SRetargetOpStack::AddNewRetargetOp(UScriptStruct* ScriptStruct)
{
	if (!EditorController.IsValid())
	{
		return; 
	}

	const UIKRetargeterController* AssetController = EditorController.Pin()->AssetController;
	if (!AssetController)
	{
		return;
	}
	
	int32 NewOpIndex = AssetController->AddRetargetOp(ScriptStruct);
	
	// ops have a chance at initial setup when first added to a stack
	FIKRetargetProcessor* Processor = EditorController.Pin()->GetRetargetProcessor();
	FIKRetargetOpBase* NewOp = AssetController->GetRetargetOpAtIndex(NewOpIndex);
	if (NewOp && Processor)
	{
		NewOp->RunInitialSetup(AssetController->GetAsset());
		Processor->SetNeedsInitialized();
	}

	RefreshStackView();
}

void SRetargetOpStack::DeleteRetargetOp(TSharedPtr<FRetargetOpStackElement> OpToDelete)
{
	const TSharedPtr<FIKRetargetEditorController> Controller = EditorController.Pin();
	if (!Controller.IsValid())
	{
		return; 
	}
	
	if (!OpToDelete.IsValid())
	{
		return;
	}
	
	Controller->AssetController->RemoveRetargetOp(OpToDelete->IndexInStack);
	RefreshStackView();
}

void SRetargetOpStack::OnSelectionChanged(
	TSharedPtr<FRetargetOpStackElement> InItem,
	ESelectInfo::Type SelectInfo)
{
	if (SelectInfo != ESelectInfo::Direct && InItem.IsValid())
	{
		EditorController.Pin()->LastSelectedOpIndex = InItem->IndexInStack;
		EditorController.Pin()->ShowDetailsForOp(InItem->IndexInStack);
	}
}

TSharedRef<ITableRow> SRetargetOpStack::MakeListRowWidget(
	TSharedPtr<FRetargetOpStackElement> InElement,
	const TSharedRef<STableViewBase>& OwnerTable)
{
	return InElement->MakeListRowWidget(
		OwnerTable,
		InElement.ToSharedRef(),
		SharedThis(this));
}

void SRetargetOpStack::RefreshStackView()
{
	const TSharedPtr<FIKRetargetEditorController> Controller = EditorController.Pin();
	if (!Controller.IsValid())
	{
		return; 
	}

	// generate all list items
	ListViewItems.Reset();
	UIKRetargeterController* AssetController = Controller->AssetController;
	const int32 NumOps = AssetController->GetNumRetargetOps();
	for (int32 OpIndex=0; OpIndex<NumOps; ++OpIndex)
	{
		const FIKRetargetOpBase* Op = AssetController->GetRetargetOpAtIndex(OpIndex);
		FString UniqueName =  FString::FromInt(OpIndex+1) + " - " + Op->GetNiceName().ToString();
		TSharedPtr<FRetargetOpStackElement> StackElement = FRetargetOpStackElement::Make(FText::FromString(UniqueName), OpIndex);
		ListViewItems.Add(StackElement);
	}

	if (NumOps && ListViewItems.IsValidIndex(EditorController.Pin()->LastSelectedOpIndex))
	{
		// restore selection
		ListView->SetSelection(ListViewItems[EditorController.Pin()->LastSelectedOpIndex]);
	}
	else
	{
		// clear selection otherwise
		ListView->ClearSelection();
	}

	ListView->RequestListRefresh();
}

FReply SRetargetOpStack::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	// TODO delete here
	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

TSharedRef<FRetargetOpStackDragDropOp> FRetargetOpStackDragDropOp::New(TWeakPtr<FRetargetOpStackElement> InElement)
{
	TSharedRef<FRetargetOpStackDragDropOp> Operation = MakeShared<FRetargetOpStackDragDropOp>();
	Operation->Element = InElement;
	Operation->Construct();
	return Operation;
}

TSharedPtr<SWidget> FRetargetOpStackDragDropOp::GetDefaultDecorator() const
{
	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(FAppStyle::GetBrush("Menu.Background"))
		[
			SNew(STextBlock)
			.Text(Element.Pin()->DisplayName)
		];
}

FReply SRetargetOpStack::OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	const TArray<TSharedPtr<FRetargetOpStackElement>> SelectedItems = ListView.Get()->GetSelectedItems();
	if (SelectedItems.Num() != 1)
	{
		return FReply::Unhandled();
	}
	
	if (MouseEvent.IsMouseButtonDown(EKeys::LeftMouseButton))
	{
		const TSharedPtr<FRetargetOpStackElement> DraggedElement = SelectedItems[0];
		const TSharedRef<FRetargetOpStackDragDropOp> DragDropOp = FRetargetOpStackDragDropOp::New(DraggedElement);
		return FReply::Handled().BeginDragDrop(DragDropOp);
	}

	return FReply::Unhandled();
}

TOptional<EItemDropZone> SRetargetOpStack::OnCanAcceptDrop(
	const FDragDropEvent& DragDropEvent,
	EItemDropZone DropZone,
	TSharedPtr<FRetargetOpStackElement> TargetItem)
{
	TOptional<EItemDropZone> ReturnedDropZone;
	
	const TSharedPtr<FRetargetOpStackDragDropOp> DragDropOp = DragDropEvent.GetOperationAs<FRetargetOpStackDragDropOp>();
	if (DragDropOp.IsValid())
	{
		ReturnedDropZone = DropZone;
	}
	
	return ReturnedDropZone;
}

FReply SRetargetOpStack::OnAcceptDrop(
	const FDragDropEvent& DragDropEvent,
	EItemDropZone DropZone,
	TSharedPtr<FRetargetOpStackElement> TargetItem)
{
	const TSharedPtr<FRetargetOpStackDragDropOp> DragDropOp = DragDropEvent.GetOperationAs<FRetargetOpStackDragDropOp>();
	if (!DragDropOp.IsValid())
	{
		return FReply::Unhandled();
	}
	
	const TSharedPtr<FIKRetargetEditorController> Controller = EditorController.Pin();
	if (!Controller.IsValid())
	{
		return FReply::Handled();
	}

	const FRetargetOpStackElement& DraggedElement = *DragDropOp.Get()->Element.Pin().Get();
	const UIKRetargeterController* AssetController = Controller->AssetController;
	int32 TargetIndexOffset = DropZone == EItemDropZone::BelowItem ? 1 : -1;
	const bool bWasReparented = AssetController->MoveRetargetOpInStack(DraggedElement.IndexInStack, TargetItem.Get()->IndexInStack + TargetIndexOffset);
	if (bWasReparented)
	{
		RefreshStackView();
	}
	
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
