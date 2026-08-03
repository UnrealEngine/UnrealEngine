// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintList.h"

#include "ControlRigEditorStyle.h"
#include "Editor.h"
#include "Editor/Constraints/Commands/ControlRigConstraintsCommands.h"
#include "Editor/Constraints/ViewModels/BakeConstraintsViewModel.h"
#include "Editor/Constraints/ViewModels/ConstraintsDetailsViewModel.h"
#include "Editor/Constraints/ViewModels/List/ConstraintListItem.h"
#include "Editor/Constraints/ViewModels/List/ConstraintsListViewModel.h"
#include "Editor/Constraints/Views/Bake/BakeViewUtils.h"
#include "Editor/Constraints/Views/Bake/SBakeConstraintsView.h"
#include "Transform/TransformConstraint.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/UICommandList.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/MultiBox/SToolBarButtonBlock.h"
#include "Input/DragAndDrop.h"
#include "SConstraintListRow.h"
#include "Styling/AppStyle.h"
#include "Styling/ToolBarStyle.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SConstraintList"

namespace UE::ControlRigEditor::ConstraintListDetail
{
/**
 * Content for one entry of the button row's toolbar. Sized to the toolbar style's shared content height so the split
 * control's two halves come out equal, and centred because a toolbar button stretches its content to the row height.
 */
static TSharedRef<SWidget> MakeToolBarEntryContent(const FToolBarStyle& InToolBarStyle, const FText& InLabel)
{
	return SNew(SBox)
		.HeightOverride(FControlRigEditorStyle::Get().GetFloat("ControlRig.Constraints.BakeToolBarContentHeight"))
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.TextStyle(&InToolBarStyle.LabelStyle)
			.Text(InLabel)
		];
}

/**
 * Adds an entry that shows nothing but its label. A slim toolbar button always reserves room for an icon whether or not
 * it has one, so handing the button its label as a custom widget replaces that content wholesale and leaves the entry
 * only as wide as its text. The label style is the toolbar's own, which is what the replaced content would have used.
 */
static void AddLabelOnlyToolBarButton(
	FToolBarBuilder& InToolBarBuilder,
	const FToolBarStyle& InToolBarStyle,
	const FText& InLabel,
	const TAttribute<FText>& InToolTip,
	const FUIAction& InAction
	)
{
	const TSharedPtr<FToolBarButtonBlock> Button = InToolBarBuilder.AddToolBarButton(InAction, NAME_None, InLabel, InToolTip);
	Button->SetCustomWidget(MakeToolBarEntryContent(InToolBarStyle, InLabel));
}

/** As above, for an entry backed by a command, which supplies both the label and the keyboard shortcut. */
static void AddLabelOnlyToolBarButton(
	FToolBarBuilder& InToolBarBuilder,
	const FToolBarStyle& InToolBarStyle,
	const TSharedPtr<const FUICommandInfo>& InCommand,
	const TAttribute<FText>& InToolTip
	)
{
	const TSharedPtr<FToolBarButtonBlock> Button =
		InToolBarBuilder.AddToolBarButton(InCommand, NAME_None, TAttribute<FText>(), InToolTip);
	Button->SetCustomWidget(MakeToolBarEntryContent(InToolBarStyle, InCommand->GetLabel()));
}
}

namespace UE::ControlRigEditor
{
void SConstraintList::Construct(
	const FArguments& InArgs,
	const TSharedRef<FConstraintsListViewModel>& InListViewModel,
	const TSharedRef<FConstraintsDetailsViewModel>& InDetailsViewModel,
	const TSharedRef<FBakeConstraintsViewModel>& InBakeViewModel,
	const TSharedRef<FUICommandList>& InCommandList
	)
{
	ListViewModel = InListViewModel;
	ListViewModel->OnListChanged().AddSP(this, &SConstraintList::OnListChanged);

	DetailsViewModel = InDetailsViewModel;
	DetailsViewModel->OnDetailsViewObjectsChanged().AddSP(this, &SConstraintList::OnEditedObjectsChanged);

	BakeViewModel = InBakeViewModel;
	CommandList = InCommandList;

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
			CreateButtonRow()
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

TSharedRef<SWidget> SConstraintList::CreateButtonRow()
{
	FSlimHorizontalToolBarBuilder ToolBarBuilder(CommandList, FMultiBoxCustomization::None);
	ToolBarBuilder.SetStyle(&FControlRigEditorStyle::Get(), "ControlRig.Constraints.BakeToolBar");
	// The row is only ever a handful of entries wide, so collapsing them into an overflow menu would only hide them.
	ToolBarBuilder.SetAllowWrapButton(false);

	const FToolBarStyle& ToolBarStyle = FControlRigEditorStyle::Get().GetWidgetStyle<FToolBarStyle>("ControlRig.Constraints.BakeToolBar");

	AddCompensateEntries(ToolBarBuilder, ToolBarStyle);
	AddQuickBakeEntries(ToolBarBuilder, ToolBarStyle);
	AddBakeEntry(ToolBarBuilder, ToolBarStyle);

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
			ToolBarBuilder.MakeWidget()
		];
}

void SConstraintList::AddCompensateEntries(FToolBarBuilder& InToolBarBuilder, const FToolBarStyle& InToolBarStyle)
{
	const FUIAction CompensateKeyAction(
		FExecuteAction::CreateSP(this, &SConstraintList::CompensateKey),
		FCanExecuteAction::CreateSP(this, &SConstraintList::CanCompensate)
		);
	ConstraintListDetail::AddLabelOnlyToolBarButton(
		InToolBarBuilder,
		InToolBarStyle,
		LOCTEXT("CompensateKey", "Compensate Key"),
		TAttribute<FText>(this, &SConstraintList::GetCompensateKeyToolTipText),
		CompensateKeyAction
		);

	const FUIAction CompensateAllKeysAction(
		FExecuteAction::CreateSP(this, &SConstraintList::CompensateAllKeys),
		FCanExecuteAction::CreateSP(this, &SConstraintList::CanCompensate)
		);
	ConstraintListDetail::AddLabelOnlyToolBarButton(
		InToolBarBuilder,
		InToolBarStyle,
		LOCTEXT("CompensateAll", "Compensate All"),
		TAttribute<FText>(this, &SConstraintList::GetCompensateAllKeysToolTipText),
		CompensateAllKeysAction
		);
}

void SConstraintList::AddQuickBakeEntries(FToolBarBuilder& InToolBarBuilder, const FToolBarStyle& InToolBarStyle)
{
	const TSharedPtr<const FUICommandInfo> QuickBakeCommand = FControlRigConstraintsCommands::Get().QuickBake;
	ConstraintListDetail::AddLabelOnlyToolBarButton(
		InToolBarBuilder,
		InToolBarStyle,
		QuickBakeCommand,
		TAttribute<FText>(this, &SConstraintList::GetQuickBakeToolTipText)
		);

	constexpr bool bSimpleComboBox = true;
	InToolBarBuilder.AddComboButton(
		FUIAction(),
		FOnGetContent::CreateSPLambda(this, [this]{ return CreateQuickBakeMenu(BakeViewModel.ToSharedRef()); }),
		TAttribute<FText>(),
		LOCTEXT("QuickBakeSettingsTooltip", "Edit the settings the quick bake uses."),
		TAttribute<FSlateIcon>(),
		bSimpleComboBox
		);
}

void SConstraintList::AddBakeEntry(FToolBarBuilder& InToolBarBuilder, const FToolBarStyle& InToolBarStyle)
{
	const FUIAction BakeAction(
		FExecuteAction::CreateSP(this, &SConstraintList::OpenBakeDialog),
		FCanExecuteAction::CreateSP(BakeViewModel.ToSharedRef(), &FBakeConstraintsViewModel::CanBake)
		);
	ConstraintListDetail::AddLabelOnlyToolBarButton(
		InToolBarBuilder,
		InToolBarStyle,
		LOCTEXT("Bake", "Bake..."),
		TAttribute<FText>(this, &SConstraintList::GetBakeToolTipText),
		BakeAction
		);
}

bool SConstraintList::CanCompensate() const
{
	return ListView.IsValid() && ListViewModel->CanCompensate(ListView->GetSelectedItems());
}

void SConstraintList::CompensateKey()
{
	ListViewModel->CompensateKey(ListView->GetSelectedItems());
}

void SConstraintList::CompensateAllKeys()
{
	ListViewModel->CompensateAllKeys(ListView->GetSelectedItems());
}

FText SConstraintList::GetCompensateKeyToolTipText() const
{
	return CanCompensate()
		? LOCTEXT("CompensateKeyTooltip", "Compensate the selected constraints' transform key at the current time.")
		: LOCTEXT("CompensateKeyUnavailableTooltip", "Select one or more constraints with a dynamic offset to compensate first.");
}

FText SConstraintList::GetCompensateAllKeysToolTipText() const
{
	return CanCompensate()
		? LOCTEXT("CompensateAllKeysTooltip", "Compensate all of the selected constraints' transform keys.")
		: LOCTEXT("CompensateAllKeysUnavailableTooltip", "Select one or more constraints with a dynamic offset to compensate first.");
}

FText SConstraintList::GetQuickBakeToolTipText() const
{
	return BakeViewModel->CanQuickBake()
		? LOCTEXT("QuickBakeTooltip", "Bake the selected constraints into the level sequence using the quick bake settings.")
		: LOCTEXT("QuickBakeNoSelectionTooltip", "Select one or more constraints to bake first.");
}

FText SConstraintList::GetBakeToolTipText() const
{
	return BakeViewModel->CanBake()
		? LOCTEXT("BakeTooltip", "Bake the selected constraints into the level sequence.")
		: LOCTEXT("BakeNoSelectionTooltip", "Select one or more constraints to bake first.");
}

void SConstraintList::OpenBakeDialog()
{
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
		SNew(SBakeConstraintsView, BakeViewModel.ToSharedRef())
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
	// The bake actions all operate on the selection, so keep the bake view model's items in step with it.
	BakeViewModel->SetItemsToBake(ListView->GetSelectedItems());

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