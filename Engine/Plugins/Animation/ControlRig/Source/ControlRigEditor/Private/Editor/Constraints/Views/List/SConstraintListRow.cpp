// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintListRow.h"

#include "ConstraintsManager.h"
#include "ControlRigEditorStyle.h"
#include "Editor/Constraints/ViewModels/BakeConstraintsViewModel.h"
#include "Editor/Constraints/ViewModels/List/ConstraintsListViewModel.h"
#include "DetailsViewArgs.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "ISequencer.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SClickableConstraintRelationship.h"
#include "SConstraintKeyStatus.h"
#include "SConstraintListRowHandle.h"
#include "Sequencer/EditModeAnimationUtil.h"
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

	// Bake: clicking quick-bakes immediately; the submenu exposes the (persisted) quick-bake settings.
	MenuBuilder.BeginSection("BakeConstraint", LOCTEXT("BakeConstraintHeader", "Bake Constraint"));
	{
		// One view model is shared by the click action and the submenu's details view, so editing the settings in the
		// submenu and then clicking the entry bakes with those settings. It lives as long as the menu captures it.
		const TArray<TSharedPtr<FConstraintListItem>> ItemsToBake = { Item };
		const TSharedRef<FBakeConstraintsViewModel> BakeViewModel =
			MakeShared<FBakeConstraintsViewModel>(ItemsToBake, UE::AnimationEditMode::GetSequencer());

		const FUIAction QuickBakeAction(FExecuteAction::CreateLambda([BakeViewModel]()
		{
			BakeViewModel->QuickBake();
		}));

		const FNewMenuDelegate SettingsSubMenu = FNewMenuDelegate::CreateLambda([BakeViewModel](FMenuBuilder& InSubMenuBuilder)
		{
			constexpr bool bNoIndent = true;
			InSubMenuBuilder.AddWidget(CreateQuickBakeSettingsView(BakeViewModel), FText::GetEmpty(), bNoIndent);
		});

		MenuBuilder.AddSubMenu(
			LOCTEXT("BakeConstraintLabel", "Quick Bake"),
			FText::Format(LOCTEXT("BakeConstraintTooltip", "Click to quick bake {0}."), ConstraintLabel),
			SettingsSubMenu,
			QuickBakeAction,
			NAME_None,
			EUserInterfaceActionType::Button);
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

TSharedRef<SWidget> SConstraintListRow::CreateQuickBakeSettingsView(const TSharedRef<FBakeConstraintsViewModel>& InViewModel)
{
	FStructureDetailsViewArgs StructureViewArgs;
	StructureViewArgs.bShowObjects = true;
	StructureViewArgs.bShowAssets = true;
	StructureViewArgs.bShowClasses = true;
	StructureViewArgs.bShowInterfaces = true;

	FDetailsViewArgs ViewArgs;
	ViewArgs.bAllowSearch = false;
	ViewArgs.bHideSelectionTip = false;
	ViewArgs.bShowObjectLabel = false;

	FPropertyEditorModule& PropertyEditor = FModuleManager::Get().LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	const TSharedRef<IStructureDetailsView> DetailsView =
		PropertyEditor.CreateStructureDetailView(ViewArgs, StructureViewArgs, TSharedPtr<FStructOnScope>());

	// The bake settings store frames as FrameNumber; show them using the sequencer's frame/timecode display.
	if (const TSharedPtr<ISequencer> Sequencer = InViewModel->GetSequencer().Pin())
	{
		DetailsView->GetDetailsView()->RegisterInstancedCustomPropertyTypeLayout("FrameNumber",
			FOnGetPropertyTypeCustomizationInstance::CreateSP(Sequencer.ToSharedRef(), &ISequencer::MakeFrameNumberDetailsCustomization));
	}

	// Quick Bake always spans the full sequence range, so the start / end frame fields don't apply here.
	DetailsView->GetDetailsView()->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda(
		[](const FPropertyAndParent& InPropertyAndParent)
		{
			const FName PropertyName = InPropertyAndParent.Property.GetFName();
			const FName StartFrameName = GET_MEMBER_NAME_CHECKED(FBakingAnimationKeySettings, StartFrame);
			const FName EndFrameName = GET_MEMBER_NAME_CHECKED(FBakingAnimationKeySettings, EndFrame);
			return PropertyName != StartFrameName && PropertyName != EndFrameName;
		}));

	DetailsView->SetStructureData(InViewModel->GetQuickBakeSettings());

	// Give the menu a consistent width; a details view left to its own devices reports a narrow width on the first frame.
	return SNew(SBox).WidthOverride(480.f)[ DetailsView->GetWidget().ToSharedRef() ];
}
}

#undef LOCTEXT_NAMESPACE