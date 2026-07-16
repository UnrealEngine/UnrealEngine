// Copyright Epic Games, Inc. All Rights Reserved.

#include "SConstraintCreationForm.h"

#include "Editor/Constraints/Commands/CommandTooltipUtils.h"
#include "Editor/Constraints/Commands/ControlRigConstraintsCommands.h"
#include "Editor/Constraints/Customizations/ConstraintCreationOptionsCustomization.h"
#include "Editor/Constraints/Customizations/FlattenedConstraintDetailCustomization.h"
#include "Editor/Constraints/Customizations/Type/ConstrainableArrayDetailsCustomization.h"
#include "Editor/Constraints/Customizations/Type/ConstrainableDetailsCustomization.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "Editor/Constraints/SConstraintsWidget.h"
#include "Editor/Constraints/ViewModels/Creation/ActorPickingViewModel.h"
#include "Editor/Constraints/ViewModels/Creation/ConstraintCreationViewModel.h"
#include "Editor/Constraints/Views/Picking/PickConstraintTargetWorkflow.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "SPositiveActionButton.h"
#include "Transform/TransformConstraint.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SToolTip.h"

#define LOCTEXT_NAMESPACE "SCreateConstraint"

namespace UE::ControlRigEditor
{
void SConstraintCreationForm::Construct(
	const FArguments& InArgs,
	const TSharedRef<FConstraintCreationViewModel>& InViewModel,
	const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel,
	const TSharedRef<FActorPickingViewModel>& InActorPickingViewModel
	)
{
	ViewModel = InViewModel;
	AutoModeViewModel = InAutoModeViewModel;
	ActorPickingViewModel = InActorPickingViewModel;
	ViewModel->OnRefreshConstraintOptionsObject().AddSP(this, &SConstraintCreationForm::RefreshConstraintOptions);

	// Used when the button is clicked without a child set: pick a child in the viewport, then create the constraint.
	ChildPickerWorkflow = MakeShared<FPickConstraintTargetWorkflow>(FOnConstrainableChanged::CreateSP(this, &SConstraintCreationForm::OnChildPicked));

	SetUpDetailsViews();
	
	ChildSlot
	[
		SNew(SVerticalBox)

		+SVerticalBox::Slot()
		.AutoHeight()
		[
			MainDetailsView.ToSharedRef()
		]

		+SVerticalBox::Slot()
		.AutoHeight()
		[
			OptionsDetailsView.ToSharedRef()
		]

		+SVerticalBox::Slot()
		.AutoHeight()
		.Padding(8.f, 2.f)
		[
			MakeButtonsRow()
		]
	];
}

TSharedRef<SHorizontalBox> SConstraintCreationForm::MakeButtonsRow()
{
	return SNew(SHorizontalBox)

		+SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SButton)
			.VAlign(VAlign_Center)
			.Text(LOCTEXT("Swap", "Swap"))
			.IsEnabled(this, &SConstraintCreationForm::CanSwapTargets)
			.ToolTip(CreateToolTip(
				TAttribute<FText>(this, &SConstraintCreationForm::GetSwapTargetsTooltip),
				FControlRigConstraintsCommands::Get().SwapChildrenAndParent)
				)
			.OnClicked(this, &SConstraintCreationForm::OnSwapTargetsClicked)
		]

		+SHorizontalBox::Slot()
		.FillWidth(1.f)
		[
			SNew(SPositiveActionButton)
			.Text(LOCTEXT("AddConstraint", "Add Constraint"))
			.IsEnabled(this, &SConstraintCreationForm::CanCreateConstraint)
			.ToolTip(CreateToolTip(
				TAttribute<FText>(this, &SConstraintCreationForm::GetCreateConstraintTooltip),
				FControlRigConstraintsCommands::Get().CreateConstraint))
			.OnClicked(this, &SConstraintCreationForm::OnCreateConstraintClicked)
		];
}

void SConstraintCreationForm::SetUpDetailsViews()
{
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	
	MainDetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	OptionsDetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);

	// Replace the default struct layout of the parent FControlRig_Constrainable member with a single target picker.
	// Instanced so it only affects this view, leaving any other panel displaying FControlRig_Constrainable untouched.
	MainDetailsView->RegisterInstancedCustomPropertyTypeLayout(
		FControlRig_Constrainable::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FConstrainableDetailsCustomization::MakeInstance, ActorPickingViewModel.ToSharedRef())
		);

	// Replace the default layout of the child FControlRig_ConstrainableArray member with a multi target picker.
	MainDetailsView->RegisterInstancedCustomPropertyTypeLayout(
		FControlRig_ConstrainableArray::StaticStruct()->GetFName(),
		FOnGetPropertyTypeCustomizationInstance::CreateStatic(&FConstrainableArrayDetailsCustomization::MakeInstance, ActorPickingViewModel.ToSharedRef())
		);

	// Replace the constraint Type enum drop-down with a single row of icon buttons (one per constraint type), and inject
	// the auto mode buttons driven by the auto mode view model.
	MainDetailsView->RegisterInstancedCustomPropertyLayout(
		UControlRig_ConstraintCreationMainOptionsObject::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FConstraintCreationOptionsCustomization::MakeInstance, AutoModeViewModel.ToSharedRef())
		);

	// Flatten the constraint's per-property categories (Offset, Axis Filter, ...) into a single "Constraint Options" category. 
	RegisterConstraintTypeCustomizations();
	
	MainDetailsView->SetObject(ViewModel->GetMainOptionsObject());
	RefreshConstraintOptions();
}

void SConstraintCreationForm::RegisterConstraintTypeCustomizations() const
{
	const auto RegisterLayout = [this](UClass* Class)
	{
		OptionsDetailsView->RegisterInstancedCustomPropertyLayout(
			Class,
			FOnGetDetailCustomizationInstance::CreateStatic(&FFlattenedConstraintDetailCustomization::MakeInstance)
		);
	};
	
	for (UTickableTransformConstraint* Constraint : FConstraintInfo::GetConfigurableConstraints())
	{
		RegisterLayout(Constraint->GetClass());
	}
	RegisterLayout(UTickableTransformConstraint::StaticClass());
	// To hide the "Active" property
	RegisterLayout(UTickableConstraint::StaticClass());
}

void SConstraintCreationForm::RefreshConstraintOptions() const
{
	OptionsDetailsView->SetObject(ViewModel->GetConstraintOptionsObject());
}

FReply SConstraintCreationForm::OnCreateConstraintClicked() const
{
	if (ViewModel->AreChildrenSet())
	{
		// Children already set: create a constraint per child straight from the configured options.
		ViewModel->CreateConstraintFromChildren();
	}
	else
	{
		// No child yet: let the user pick one in the viewport. OnChildPicked creates the constraint once a child is picked.
		ChildPickerWorkflow->BeginActorPicking();
	}

	return FReply::Handled();
}

bool SConstraintCreationForm::CanCreateConstraint() const
{
	return ViewModel->IsParentSet();
}

FText SConstraintCreationForm::GetCreateConstraintTooltip() const
{
	if (!ViewModel->IsParentSet())
	{
		return LOCTEXT("AddConstraint_NoParent_Tooltip", "Select a parent first.");
	}

	if (ViewModel->AreChildrenSet())
	{
		return FText::Format(
			LOCTEXT("AddConstraint_FromChildren_Tooltip", "Add constraints from '{0}' to '{1}'."),
			ViewModel->GetChildLabel(),
			ViewModel->GetParentLabel());
	}

	return FText::Format(
		LOCTEXT("AddConstraint_PickChild_Tooltip", "Pick a child in the viewport to constrain to '{0}'."),
		ViewModel->GetParentLabel());
}

FReply SConstraintCreationForm::OnSwapTargetsClicked() const
{
	ViewModel->SwapChildrenAndParent();
	return FReply::Handled();
}

bool SConstraintCreationForm::CanSwapTargets() const
{
	return ViewModel->CanSwapChildrenAndParent();
}

FText SConstraintCreationForm::GetSwapTargetsTooltip() const
{
	if (!ViewModel->CanSwapChildrenAndParent())
	{
		return LOCTEXT("Swap_Disabled_Tooltip", "Set both a parent and a child to swap them.");
	}

	return LOCTEXT("Swap_Tooltip", "Swap the parent and the child.");
}

void SConstraintCreationForm::OnChildPicked(const FConstrainable& InChild) const
{
	if (ViewModel->CanConstraint(InChild))
	{
		ViewModel->CreateConstraint(InChild);
	}
}
}

#undef LOCTEXT_NAMESPACE
