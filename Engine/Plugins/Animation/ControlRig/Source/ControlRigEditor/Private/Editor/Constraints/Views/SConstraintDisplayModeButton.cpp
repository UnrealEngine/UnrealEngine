// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintDisplayModeButton.h"

#include "ControlRigEditorStyle.h"
#include "Editor/Constraints/ViewModels/ConstraintsDisplayModeViewModel.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"

#define LOCTEXT_NAMESPACE "SConstraintDisplayModeButton"

namespace UE::ControlRigEditor
{
namespace DisplayModeButtonDetail
{
static const FCheckBoxStyle* GetStyle(EConstraintsDisplayMode InMode)
{
	static_assert(static_cast<int32>(EConstraintsDisplayMode::Count) == 3, "Update this switch");
	switch (InMode)
	{
	case EControlRigEditor_ConstraintsDisplayMode::CreateConstrains:
		return &FControlRigEditorStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ControlRig.Constraints.CreateConstraints");
	case EControlRigEditor_ConstraintsDisplayMode::ViewConstraints:
		return &FControlRigEditorStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ControlRig.Constraints.ViewConstraints");
	case EControlRigEditor_ConstraintsDisplayMode::All:
		return &FControlRigEditorStyle::Get().GetWidgetStyle<FCheckBoxStyle>("ControlRig.Constraints.All");
	default: checkNoEntry(); return nullptr;
	}
}

static FText GetTooltip(EConstraintsDisplayMode InMode)
{
	static_assert(static_cast<int32>(EConstraintsDisplayMode::Count) == 3, "Update this switch");
	switch (InMode)
	{
	case EControlRigEditor_ConstraintsDisplayMode::CreateConstrains:
		return LOCTEXT("CreateConstraintsTooltip", "Show only the controls for creating new constraints");
	case EControlRigEditor_ConstraintsDisplayMode::ViewConstraints:
		return LOCTEXT("ViewConstraintsTooltip", "Show only the list of existing constraints");
	case EControlRigEditor_ConstraintsDisplayMode::All:
		return LOCTEXT("AllTooltip", "Show both the creation controls and the list of constraints");
	default: checkNoEntry(); return FText::GetEmpty();
	}
}
}

void SConstraintDisplayModeButton::Construct(const FArguments& InArgs, const TSharedRef<FConstraintsDisplayModeViewModel>& InModel)
{
	ViewModel = InModel;
	DisplayedMode = InArgs._DisplayedMode;
	
	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(16.f)
		.HeightOverride(16.f)
		[
			SNew(SCheckBox)
			.Style(DisplayModeButtonDetail::GetStyle(InArgs._DisplayedMode))
			.ToolTipText(DisplayModeButtonDetail::GetTooltip(InArgs._DisplayedMode))
			.IsChecked(this, &SConstraintDisplayModeButton::IsChecked)
			.OnCheckStateChanged(this, &SConstraintDisplayModeButton::OnButtonClicked)
		]
	];
}

ECheckBoxState SConstraintDisplayModeButton::IsChecked() const
{
	return ViewModel->GetDisplayMode() == DisplayedMode ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void SConstraintDisplayModeButton::OnButtonClicked(ECheckBoxState CheckBoxState)
{
	if (CheckBoxState == ECheckBoxState::Checked)
	{
		ViewModel->SetDisplayMode(DisplayedMode);
	}
}
}

#undef LOCTEXT_NAMESPACE

