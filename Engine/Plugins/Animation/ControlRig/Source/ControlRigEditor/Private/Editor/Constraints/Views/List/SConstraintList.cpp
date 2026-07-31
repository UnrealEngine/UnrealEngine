// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintList.h"

#include "ControlRigEditorStyle.h"
#include "Editor.h"
#include "Editor/Constraints/ViewModels/BakeConstraintsViewModel.h"
#include "Editor/Constraints/ViewModels/ConstraintsDetailsViewModel.h"
#include "Editor/Constraints/ViewModels/List/ConstraintListItem.h"
#include "Editor/Constraints/ViewModels/List/ConstraintsListViewModel.h"
#include "Editor/Constraints/Views/Bake/SBakeConstraintsView.h"
#include "Transform/TransformConstraint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ISequencer.h"
#include "Input/DragAndDrop.h"
#include "SConstraintListRow.h"
#include "Sequencer/EditModeAnimationUtil.h"
#include "Styling/AppStyle.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SConstraintList"

namespace UE::ControlRigEditor
{
void SConstraintList::Construct(
	const FArguments& InArgs,
	const TSharedRef<FConstraintsListViewModel>& InListViewModel,
	const TSharedRef<FConstraintsDetailsViewModel>& InDetailsViewModel
	)
{
	ListViewModel = InListViewModel;
	ListViewModel->OnListChanged().AddSP(this, &SConstraintList::OnListChanged);
	
	DetailsViewModel = InDetailsViewModel;
	DetailsViewModel->OnDetailsViewObjectsChanged().AddSP(this, &SConstraintList::OnEditedObjectsChanged);

	OnRequestShowDelegate = InArgs._OnRequestShow;

	ChildSlot
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		[
			CreateSelectionWidgetRow()
		]

		+SVerticalBox::Slot()
		.FillHeight(1.f)
		.Padding(0.f, 2.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(FControlRigEditorStyle::Get().GetBrush("ControlRig.Constraints.ListBackground"))
			.Padding(2.f)
			[
				CreateConstraintListView()
			]
		]

		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 0.f)
		[
			CreateBakeButtonRow()
		]
	];
}

TSharedRef<SWidget> SConstraintList::CreateSelectionWidgetRow()
{
	return // Mimic a details panel "name"/"value" row.
		SNew(SSplitter)
		.Style(FAppStyle::Get(), "DetailsView.Splitter")
		.PhysicalSplitterHandleSize(1.0f)
		.HitDetectionSplitterHandleSize(5.0f)

		// Name slot. Matches the details panel's default name/value split (name = 1 - value column width).
		+ SSplitter::Slot()
		.Value(0.4f)
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.HAlign(HAlign_Left)
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SBox)
				.WidthOverride(14.0f)
			]

			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.Padding(2.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(STextBlock)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				.Text(LOCTEXT("ShowLabel", "Show"))
			]
		]

		// Value slot. Matches the details panel's default value column width (FDetailColumnSizeData).
		+ SSplitter::Slot()
		.Value(0.6f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.VAlign(VAlign_Center)
			.Padding(4.f, 0.f)
			[
				CreateSelectionComboButton()
			]
		];
}

TSharedRef<SWidget> SConstraintList::CreateSelectionComboButton()
{
	return SNew(SComboButton)
		.OnGetMenuContent_Lambda([this]()
		{
			FMenuBuilder MenuBuilder(true, nullptr);
				
			MenuBuilder.BeginSection("Constraints");
			for (int32 Index = 0; Index < static_cast<int32>(EShowConstraints::Count); ++Index)
			{
				const EShowConstraints Constraints = static_cast<EShowConstraints>(Index);
				FUIAction ItemAction(FExecuteAction::CreateSP(this, &SConstraintList::OnSelectShowConstraints, Constraints));
				const TAttribute<FText> Text = ListViewModel->GetShowConstraintsText(Constraints);
				const TAttribute<FText> Tooltip = ListViewModel->GetShowConstraintsTooltip(Constraints);
				MenuBuilder.AddMenuEntry(Text, Tooltip, FSlateIcon(), ItemAction);
			}
			MenuBuilder.EndSection();

			return MenuBuilder.MakeWidget();
		})
		.ButtonContent()
		[
			SNew(SHorizontalBox)

			+SHorizontalBox::Slot()
			[
				SNew(STextBlock)
				.Text_Lambda([this](){ return ListViewModel->GetShowConstraintsName(); })
				.ToolTipText_Lambda([this]() { return ListViewModel->GetShowConstraintsTooltip(); })
			]
		];
}

TSharedRef<SWidget> SConstraintList::CreateConstraintListView()
{
	return SAssignNew(ListView, SListView<TSharedPtr<FConstraintListItem>>)
		.SelectionMode(ESelectionMode::Multi)
		.ListItemsSource(&ListViewModel->GetListItems())
		.OnGenerateRow(this, &SConstraintList::OnGenerateRow)
		.OnSelectionChanged(this, &SConstraintList::OnListViewSelectionChanged);
}

TSharedRef<SWidget> SConstraintList::CreateBakeButtonRow()
{
	return SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SSpacer)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		[
			SNew(SButton)
			.Text(LOCTEXT("Bake", "Bake..."))
			.ToolTipText_Lambda([this]()
			{
				const bool bHasSelection = ListView.IsValid() && ListView->GetNumItemsSelected() > 0;
				return bHasSelection
					? LOCTEXT("BakeTooltip", "Bake the selected constraints into the level sequence.")
					: LOCTEXT("BakeNoSelectionTooltip", "Select one or more constraints to bake first.");
			})
			.IsEnabled_Lambda([this]()
			{
				return ListView.IsValid() && ListView->GetNumItemsSelected() > 0;
			})
			.OnClicked(this, &SConstraintList::OnBakeClicked)
		];
}

FReply SConstraintList::OnBakeClicked() const
{
	const TWeakPtr<ISequencer> WeakSequencer = AnimationEditMode::GetSequencer();
	const TArray<TSharedPtr<FConstraintListItem>> Selection = ListView->GetSelectedItems();
	if (Selection.IsEmpty() || !WeakSequencer.IsValid())
	{
		return FReply::Handled();
	}

	// The view model owns its own copy of the selected items; the bake view drives it.
	const TSharedRef<FBakeConstraintsViewModel> BakeViewModel = MakeShared<FBakeConstraintsViewModel>(Selection, WeakSequencer);

	// Place the window near the cursor, but adjusted so it stays within the cursor's monitor work area.
	// The same size used to init the window drives the fit calculation, so the two stay in sync.
	const FVector2f WindowSize(400.f, 450.f);
	const FVector2D CursorPos = FSlateApplication::Get().GetCursorPos();
	const FSlateRect Anchor(static_cast<float>(CursorPos.X), static_cast<float>(CursorPos.Y), static_cast<float>(CursorPos.X), static_cast<float>(CursorPos.Y));
	const FVector2D WindowPos = FSlateApplication::Get().CalculatePopupWindowPosition(Anchor, WindowSize, true, FVector2f::ZeroVector, Orient_Vertical);

	TSharedRef<SWindow> Window = SNew(SWindow)
		.Title(LOCTEXT("BakeConstraintsTitle", "Bake Constraints"))
		.CreateTitleBar(true)
		.Type(EWindowType::Normal)
		.SizingRule(ESizingRule::Autosized)
		.ClientSize(WindowSize)
		.ScreenPosition(WindowPos)
		.FocusWhenFirstShown(true)
		.ActivationPolicy(EWindowActivationPolicy::FirstShown);

	const TWeakPtr<SWindow> WeakWindow = Window;
	Window->SetContent(
		SNew(SBakeConstraintsView, BakeViewModel)
		.OnRequestClose_Lambda([WeakWindow]()
		{
			if (const TSharedPtr<SWindow> Window = WeakWindow.Pin())
			{
				Window->RequestDestroyWindow();
			}
		})
	);

	Window->MoveWindowTo(WindowPos);
	GEditor->EditorAddModalWindow(Window);

	return FReply::Handled();
}

TSharedRef<ITableRow> SConstraintList::OnGenerateRow(TSharedPtr<FConstraintListItem> InItem, const TSharedRef<STableViewBase>& OwnerTable)
{
	return SNew(SConstraintListRow, OwnerTable, InItem, ListViewModel)
		.IsSelected_Lambda([this, InItem]()
		{
			return ListView.IsValid() && ListView->IsItemSelected(InItem);
		})
		.OnCanAcceptDrop(this, &SConstraintList::OnRowCanAcceptDrop)
		.OnAcceptDrop(this, &SConstraintList::OnRowAcceptDrop)
		.OnDeleteItem(this, &SConstraintList::OnDeleteRowItem);
}

void SConstraintList::OnDeleteRowItem(const TSharedPtr<FConstraintListItem>& InItem)
{
	ListViewModel->DeleteConstraints({ InItem });
}

TOptional<EItemDropZone> SConstraintList::OnRowCanAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FConstraintListItem> TargetItem)
{
	const TSharedPtr<FConstraintListItemDragDropOp> Operation = DragDropEvent.GetOperationAs<FConstraintListItemDragDropOp>();
	if (!Operation.IsValid() || !Operation->GetItem().IsValid())
	{
		return TOptional<EItemDropZone>();
	}

	// Reordering only happens between rows, so collapse "onto" to "above".
	return DropZone == EItemDropZone::OntoItem ? EItemDropZone::AboveItem : DropZone;
}

FReply SConstraintList::OnRowAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TSharedPtr<FConstraintListItem> TargetItem)
{
	const TSharedPtr<FConstraintListItemDragDropOp> Operation = DragDropEvent.GetOperationAs<FConstraintListItemDragDropOp>();
	if (!Operation.IsValid() || !Operation->GetItem().IsValid())
	{
		return FReply::Unhandled();
	}

	int32 TargetIndex = ListViewModel->GetListItems().IndexOfByKey(TargetItem);
	if (TargetIndex == INDEX_NONE)
	{
		return FReply::Unhandled();
	}

	if (DropZone == EItemDropZone::BelowItem)
	{
		++TargetIndex;
	}

	ListViewModel->MoveConstraintToIndex(Operation->GetItem(), TargetIndex);
	return FReply::Handled();
}

FReply SConstraintList::OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent)
{
	if (InKeyEvent.GetKey() == EKeys::Escape)
	{
		ListView->ClearSelection();
		return FReply::Handled();
	}
	
	if (InKeyEvent.GetKey() == EKeys::Delete)
	{
		ListViewModel->DeleteConstraints(ListView->GetSelectedItems());
		return FReply::Handled();
	}

	return SCompoundWidget::OnKeyDown(MyGeometry, InKeyEvent);
}

void SConstraintList::OnListChanged()
{
	if (!ListView.IsValid())
	{
		return;
	}

	ListView->RequestListRefresh();

	// Select (and scroll to) the constraints the view model flagged, e.g. just-created or a just-reordered one.
	const TArray<TSharedPtr<FConstraintListItem>> ItemsToSelect = ListViewModel->GetItemsToSelect();
	if (!ItemsToSelect.IsEmpty())
	{
		ListView->ClearSelection();
		ListView->SetItemSelection(ItemsToSelect, true, ESelectInfo::Direct);
		ListView->RequestScrollIntoView(ItemsToSelect[0]);
		
		OnRequestShowDelegate.ExecuteIfBound();
	}
}

void SConstraintList::OnListViewSelectionChanged(TSharedPtr<FConstraintListItem> InItem, ESelectInfo::Type InSelectInfo)
{
	// Direct selection is the view model driving the list (e.g. from a highlight sync); reporting it back would echo.
	if (InSelectInfo != ESelectInfo::Direct)
	{
		TArray<TWeakObjectPtr<UTickableConstraint>> SelectedConstraints;
		for (const TSharedPtr<FConstraintListItem>& Item : ListView->GetSelectedItems())
		{
			SelectedConstraints.Add(Item->Constraint);
		}

		ListViewModel->NotifySelectionChange(SelectedConstraints);
	}

	if (!bIsSyncingSelection)
	{
		const TGuardValue<bool> SyncGuard(bIsSyncingSelection, true);

		DetailsViewModel->ClearEditedConstraints();
		for (const TSharedPtr<FConstraintListItem>& Item : ListView->GetSelectedItems())
		{
			DetailsViewModel->AddEditedConstraint(Cast<UTickableTransformConstraint>(Item->Constraint.Get()));
		}
	}
}

void SConstraintList::OnSelectShowConstraints(EShowConstraints InShowConstraints)
{
	ListViewModel->SetShowConstraints(InShowConstraints);
}

void SConstraintList::OnEditedObjectsChanged()
{
	if (bIsSyncingSelection || !ListView.IsValid())
	{
		return;
	}

	// The edited set no longer reflects this list's selection (e.g. it reverted to the creation defaults), so drop the stale highlight.
	if (!DetailsViewModel->IsEditingSelectedObjects())
	{
		const TGuardValue<bool> SyncGuard(bIsSyncingSelection, true);
		ListView->ClearSelection();
	}
}
}

#undef LOCTEXT_NAMESPACE