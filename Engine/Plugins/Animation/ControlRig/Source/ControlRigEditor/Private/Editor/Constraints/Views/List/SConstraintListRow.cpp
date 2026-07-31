// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintListRow.h"

#include "ConstraintsManager.h"
#include "ControlRigEditorStyle.h"
#include "Editor/Constraints/ViewModels/List/ConstraintsListViewModel.h"
#include "DetailsViewArgs.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SClickableConstraintRelationship.h"
#include "SConstraintKeyStatus.h"
#include "SConstraintListRowHandle.h"
#include "Styling/AppStyle.h"
#include "Transform/TransformConstraint.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMenuAnchor.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "SConstraintListRow"

namespace UE::ControlRigEditor
{
TSharedRef<FConstraintListItemDragDropOp> FConstraintListItemDragDropOp::New(const TSharedPtr<FConstraintListItem>& InItem)
{
	TSharedRef<FConstraintListItemDragDropOp> Operation = MakeShared<FConstraintListItemDragDropOp>();
	Operation->Item = InItem;
	Operation->CurrentHoverText = InItem.IsValid() ? FText::FromString(InItem->GetLabel()) : FText::GetEmpty();
	Operation->SetupDefaults();
	// Show a closed grab hand for the duration of the drag; the cursor resets automatically when the op is destroyed.
	Operation->MouseCursor = EMouseCursor::GrabHandClosed;
	Operation->Construct();
	return Operation;
}

void SConstraintListRow::Construct(
	const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTable,
	const TSharedPtr<FConstraintListItem>& InItem, const TSharedPtr<FConstraintsListViewModel>& InViewModel
	)
{
	Item = InItem;
	ViewModel = InViewModel;
	IsSelected = InArgs._IsSelected;
	OnDeleteItem = InArgs._OnDeleteItem;

	STableRow::Construct(
		STableRow::FArguments()
		.Style(&FControlRigEditorStyle::Get(), "ControlRig.Constraints.TableRow")
		.OnCanAcceptDrop(InArgs._OnCanAcceptDrop)
		.OnAcceptDrop(InArgs._OnAcceptDrop)
		.Content()
		[
			SNew(SBox)
			.Padding(2.f)
			[
				MakeRowContent(InArgs)
			]
		],
		InOwnerTable);
}

TSharedRef<SWidget> SConstraintListRow::MakeRowContent(const FArguments& InArgs)
{
	return SAssignNew(ContextMenuAnchor, SMenuAnchor)
	// Below the row, flipping above automatically when the row is near the screen bottom.
	.Placement(MenuPlacement_BelowAnchor)
	.OnGetMenuContent(this, &SConstraintListRow::CreateContextMenu)
	[
		SNew(SBorder)
		.BorderImage(this, &SConstraintListRow::GetRowBackgroundBrush)
		.Padding(FMargin(4.f, 2.f))
		[
			SNew(SHorizontalBox)

			// Drag handle for reordering.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(0.f, 0.f, 4.f, 0.f))
			[
				SNew(SConstraintListRowHandle, Item)
			]

			// Constraint relationship: type icon and "Child -> Parent" labels.
			// Absorbs whatever the buttons leave over, so it is the part that gives way on a narrow row.
			+ SHorizontalBox::Slot()
			.FillWidth(1.f)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(2.f)
			[
				SNew(SClickableConstraintRelationship, Item, ViewModel)
				.IsSelected(IsSelected)
			]

			// Edit / key / delete buttons. Sized to their content and laid out last, so they stay at the right end of the
			// row and remain reachable no matter how narrow the list gets.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(8.f, 0.f, 0.f, 0.f))
			[
				CreateButtonArea(InArgs)
			]
		]
	];
}

TSharedRef<SWidget> SConstraintListRow::CreateButtonArea(const FArguments& InArgs)
{
	return SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f)
		[
			SNew(SButton)
			.ButtonStyle(&FControlRigEditorStyle::Get().GetWidgetStyle<FButtonStyle>("ControlRig.Constraints.IconButton"))
			.ContentPadding(FControlRigEditorStyle::Get().GetFloat("ControlRig.Constraints.IconButtonPadding"))
			.ToolTipText(LOCTEXT("EditConstraint_Tooltip", "Edit this constraint."))
			.OnClicked(this, &SConstraintListRow::OnEditClicked)
			.IsFocusable(false)
			[
				SNew(SImage)
				.Image(FControlRigEditorStyle::Get().GetBrush("ControlRig.Constraints.Edit"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		]

		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f)
		[
			SNew(SConstraintKeyStatus, Item, ViewModel)
		]
		
		+SHorizontalBox::Slot()
		.AutoWidth()
		.Padding(2.f)
		[
			SNew(SButton)
			.ButtonStyle(&FControlRigEditorStyle::Get().GetWidgetStyle<FButtonStyle>("ControlRig.Constraints.IconButton"))
			.ContentPadding(FControlRigEditorStyle::Get().GetFloat("ControlRig.Constraints.IconButtonPadding"))
			.ToolTipText(LOCTEXT("DeleteConstraint_Tooltip", "Delete this constraint."))
			.OnClicked(this, &SConstraintListRow::OnDeleteClicked)
			.IsFocusable(false)
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Delete"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
		];
}

const FSlateBrush* SConstraintListRow::GetRowBackgroundBrush() const
{
	// Selected rows get a primary (blue) outline; everything else uses the default gray outline.
	const FName SelectedBrush("ControlRig.Constraints.RowBackground.Selected");
	const FName DefaultBrush("ControlRig.Constraints.RowBackground");
	return FControlRigEditorStyle::Get().GetBrush(IsItemSelected() ? SelectedBrush : DefaultBrush);
}

FReply SConstraintListRow::OnEditClicked()
{
	// Reuse the right-click menu as the edit surface, anchored below the row.
	ContextMenuAnchor->SetIsOpen(true);
	return FReply::Handled();
}

FReply SConstraintListRow::OnDeleteClicked()
{
	OnDeleteItem.ExecuteIfBound(Item);
	return FReply::Handled();
}

FReply SConstraintListRow::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	// The anchor summons CreateContextMenu() lazily and re-fits it on screen each tick; guard here so we don't open an
	// empty popup for a row whose menu would have no content.
	const UTickableConstraint* Constraint = Item.IsValid() ? Item->Constraint.Get() : nullptr;
	const bool bCanShowMenu = Constraint != nullptr;
	
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton && bCanShowMenu)
	{
		ContextMenuAnchor->SetIsOpen(true);
		return FReply::Handled();
	}

	return STableRow::OnMouseButtonUp(MyGeometry, MouseEvent);
}

TSharedRef<SWidget> SConstraintListRow::CreateContextMenu()
{
	UTickableConstraint* Constraint = Item.IsValid() ? Item->Constraint.Get() : nullptr;
	if (!Constraint || !ViewModel.IsValid())
	{
		return SNullWidget::NullWidget;
	}

	const FText ConstraintLabel = FText::FromString(Item->GetLabel());

	constexpr bool bCloseAfterSelection = true;
	FMenuBuilder MenuBuilder(bCloseAfterSelection, nullptr);

	// Edit Constraint: an inline details view of the constraint's own properties.
	MenuBuilder.BeginSection("EditConstraint", LOCTEXT("EditConstraintHeader", "Edit Constraint"));
	{
		MenuBuilder.AddWidget(CreateConstraintDetailsView(Constraint), FText::GetEmpty(), true);
	}
	MenuBuilder.EndSection();

	// Keys: compensate the constraint's transform keys (only for dynamic-offset constraints with a sequencer).
	if (ViewModel->CanCompensate(Item))
	{
		const TSharedPtr<FConstraintListItem> MenuItem = Item;
		const TSharedPtr<FConstraintsListViewModel> MenuViewModel = ViewModel;
		MenuBuilder.BeginSection("KeyConstraint", LOCTEXT("KeyConstraintHeader", "Keys"));
		{
			MenuBuilder.AddMenuEntry(
				LOCTEXT("CompensateKeyLabel", "Compensate Key"),
				FText::Format(LOCTEXT("CompensateKeyTooltip", "Compensate transform key for {0}."), ConstraintLabel),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([MenuItem, MenuViewModel]()
				{
					MenuViewModel->CompensateKey(MenuItem);
				})),
				NAME_None,
				EUserInterfaceActionType::Button);

			MenuBuilder.AddMenuEntry(
				LOCTEXT("CompensateAllKeysLabel", "Compensate All Keys"),
				FText::Format(LOCTEXT("CompensateAllKeysTooltip", "Compensate all transform keys for {0}."), ConstraintLabel),
				FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([MenuItem, MenuViewModel]()
				{
					MenuViewModel->CompensateAllKeys(MenuItem);
				})),
				NAME_None,
				EUserInterfaceActionType::Button);
		}
		MenuBuilder.EndSection();
	}

	return MenuBuilder.MakeWidget();
}

TSharedRef<SWidget> SConstraintListRow::CreateConstraintDetailsView(UTickableConstraint* InConstraint)
{
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.bCustomFilterAreaLocation = true;
	DetailsViewArgs.bCustomNameAreaLocation = true;
	DetailsViewArgs.bHideSelectionTip = true;
	DetailsViewArgs.bLockable = false;
	DetailsViewArgs.bUpdatesFromSelection = false;
	DetailsViewArgs.bShowOptions = false;
	DetailsViewArgs.bShowModifiedPropertiesOption = false;
	DetailsViewArgs.ColumnWidth = 0.35f;

	const TSharedRef<IDetailsView> DetailsView =
		FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor").CreateDetailView(DetailsViewArgs);

	// Hide the offset-related properties that don't apply to look-at constraints.
	const bool bIsLookAtConstraint = InConstraint->GetClass() == UTickableLookAtConstraint::StaticClass();
	DetailsView->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
		[bIsLookAtConstraint](const FPropertyAndParent& InPropertyAndParent)
		{
			const FName PropertyName = InPropertyAndParent.Property.GetFName();
			if (!bIsLookAtConstraint)
			{
				return PropertyName != GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bUseCurrentOffset);
			}

			static const FName MaintainOffsetPropName = GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bMaintainOffset);
			static const FName DynamicOffsetPropName = GET_MEMBER_NAME_CHECKED(UTickableTransformConstraint, bDynamicOffset);
			return PropertyName != MaintainOffsetPropName && PropertyName != DynamicOffsetPropName;
		}));

	// Properties flagged DisableEditOnInstance are editable only on static constraints.
	const UConstraintsManager* Manager = UConstraintsManager::Find(InConstraint->GetWorld());
	const bool bIsStatic = Manager ? Manager->IsStaticConstraint(InConstraint) : false;
	const auto IsPropertyReadOnly = [bIsStatic](const FProperty* InProperty)
	{
		return InProperty && InProperty->HasAnyPropertyFlags(CPF_DisableEditOnInstance) && !bIsStatic;
	};
	DetailsView->SetIsPropertyReadOnlyDelegate(FIsPropertyReadOnly::CreateLambda(
		[IsPropertyReadOnly](const FPropertyAndParent& InPropertyAndParent)
		{
			return IsPropertyReadOnly(&InPropertyAndParent.Property)
				|| InPropertyAndParent.ParentProperties.ContainsByPredicate(IsPropertyReadOnly);
		}));

	DetailsView->SetObject(InConstraint);

	// Give the menu a consistent width; a details view left to its own devices reports a narrow width on the first frame.
	return SNew(SBox).WidthOverride(480.f)[ DetailsView ];
}

}

#undef LOCTEXT_NAMESPACE