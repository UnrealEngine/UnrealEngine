// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintRelationship.h"

#include "ControlRigEditorStyle.h"
#include "DetailLayoutBuilder.h"
#include "Editor/Constraints/SConstraintsWidget.h"
#include "Editor/Constraints/ViewModels/List/ConstraintListItem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SConstraintRelationship"

namespace UE::ControlRigEditor
{
void SConstraintRelationship::Construct(const FArguments& InArgs, const TSharedPtr<FConstraintListItem>& InItem)
{
	Item = InItem;
	IsSelected = InArgs._IsSelected;

	ChildSlot
	[
		SNew(SBorder)
		.BorderImage(this, &SConstraintRelationship::GetBackgroundBrush)
		.ToolTipText(this, &SConstraintRelationship::GetToolTipText)
		[
			SNew(SHorizontalBox)

			// Constraint type icon.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(8.f, 2.f, 3.f, 2.f))
			[
				SNew(SImage)
				.Image(FConstraintInfo::GetBrush(static_cast<uint8>(Item->Type)))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]

			// Child (constrained) label.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(0.f, 2.f))
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(this, &SConstraintRelationship::GetChildLabelText)
			]

			// Arrow pointing from the child to its parent.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(4.f, 2.f))
			[
				SNew(SImage)
				.Image(FControlRigEditorStyle::Get().GetBrush("ControlRig.Constraints.ChildToParent"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]

			// Parent (constraining) label.
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Left)
			.Padding(FMargin(0.f, 2.f, 4.f, 2.f))
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.Text(this, &SConstraintRelationship::GetParentLabelText)
			]
		]
	];
}

const FSlateBrush* SConstraintRelationship::GetBackgroundBrush() const
{
	const FName ActiveSelected("ControlRig.Constraints.RelationshipBackground.Active.Selected");
	const FName ActiveUnselected("ControlRig.Constraints.RelationshipBackground.Active.Unselected");
	const FName InactiveSelected("ControlRig.Constraints.RelationshipBackground.Inactive.Selected");
	const FName InactiveUnselected("ControlRig.Constraints.RelationshipBackground.Inactive.Unselected");

	const bool bIsSelected = IsSelected.Get(false);

	FName BrushName;
	if (Item->IsActive())
	{
		BrushName = bIsSelected ? ActiveSelected : ActiveUnselected;
	}
	else
	{
		BrushName = bIsSelected ? InactiveSelected : InactiveUnselected;
	}

	return FControlRigEditorStyle::Get().GetBrush(BrushName);
}

FText SConstraintRelationship::GetToolTipText() const
{
	if (!Item.IsValid())
	{
		return FText::GetEmpty();
	}

	const FText ChildLabel = FText::FromString(Item->GetChildLabel());
	const FText ParentLabel = FText::FromString(Item->GetParentLabel());

	const FText StateText = Item->IsActive()
		? LOCTEXT("Active", "Constraint is active.")
		: LOCTEXT("Inactive", "Constraint is inactive.");

	return FText::Format(
		LOCTEXT("ToolTipFormat", "{0} (child) is constrained to {1} (parent).\n{2}"),
		ChildLabel, ParentLabel, StateText);
}

FText SConstraintRelationship::GetChildLabelText() const
{
	return Item.IsValid() ? FText::FromString(Item->GetChildLabel()) : FText::GetEmpty();
}

FText SConstraintRelationship::GetParentLabelText() const
{
	return Item.IsValid() ? FText::FromString(Item->GetParentLabel()) : FText::GetEmpty();
}
}

#undef LOCTEXT_NAMESPACE
