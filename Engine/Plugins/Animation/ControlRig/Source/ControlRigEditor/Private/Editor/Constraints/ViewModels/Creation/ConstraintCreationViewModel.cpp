// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintCreationViewModel.h"

#include "ConstraintsManager.h"
#include "ControlRig.h"
#include "ControlRigGizmoActor.h"
#include "ISequencer.h"
#include "LevelEditorViewport.h"
#include "MovieScene.h"
#include "ScopedTransaction.h"
#include "Editor/Constraints/ConstraintCreationOptions.h"
#include "Editor/Constraints/ConstraintsUtils.h"
#include "Editor/Constraints/Data/Constrainable.h"
#include "Editor/Constraints/Data/ConstraintInfo.h"
#include "Sequencer/ControlRigParameterTrackEditor.h"
#include "Sequencer/EditModeAnimationUtil.h"
#include "Transform/TransformConstraint.h"
#include "Transform/TransformConstraintUtil.h"
#include "SControlRigDismissDependencyDialog.h"

#define LOCTEXT_NAMESPACE "ConstraintCreationViewModel"

namespace UE::ControlRigEditor
{
namespace CreationPrivate
{
// Returns the display label for InConstrainable (actor name, optionally suffixed with the socket), or empty text when unset.
static FText GetConstrainableLabel(const FControlRig_Constrainable& InConstrainable)
{
	const AActor* Actor = InConstrainable.GetActor();
	if (!Actor)
	{
		return FText::GetEmpty();
	}

	FString Label = Actor->GetActorLabel();
	if (InConstrainable.Socket != NAME_None)
	{
		Label = Label + TEXT(":") + InConstrainable.Socket.ToString();
	}
	return FText::FromString(Label);
}

// Returns the existing constraint of InConstraintType that InChild is the child of (regardless of parent), or nullptr.
static UTickableConstraint* FindConstraintOfType(const AActor* InChild, ETransformConstraintType InConstraintType)
{
	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (!World)
	{
		return nullptr;
	}

	TArray<TWeakObjectPtr<UTickableConstraint>> Constraints;
	UE::TransformConstraintUtil::GetParentConstraints(World, InChild, Constraints);
	const TWeakObjectPtr<UTickableConstraint>* Found = Constraints.FindByPredicate([InConstraintType](const TWeakObjectPtr<UTickableConstraint>& InConstraint)
	{
		const UTickableTransformConstraint* TransformConstraint = Cast<UTickableTransformConstraint>(InConstraint.Get());
		return TransformConstraint && TransformConstraint->GetType() == static_cast<int64>(InConstraintType);
	});
	return Found ? Found->Get() : nullptr;
}

// Creates a constraint of InConstraintType between each of InChildren and InParent.
static bool CreateConstraint(
	AActor& InChild,
	const FControlRig_Constrainable& InParent,
	const ETransformConstraintType InConstraintType,
	const FSequencerCreationOptions& InOptions
	)
{
	UObject* Parent = InParent.GetObject();
	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (!Parent || !(World))
	{
		return false;
	}
	
	const AControlRigShapeActor* ChildActor = Cast<AControlRigShapeActor>(&InChild);
	const UControlRig* ControlRig = ChildActor ? ChildActor->ControlRig.Get() : nullptr;
	// Enable the dependency dialog when creating a constraint for children that are control rig controls
	TOptional<FControlRigDismissDependencyDialogGuard> DependencyDialogGuard = ControlRig 
		? FControlRigDismissDependencyDialogGuard(ControlRig->GetHierarchy()) : TOptional<FControlRigDismissDependencyDialogGuard>();
	const auto ValidDependency = [&DependencyDialogGuard](){ DependencyDialogGuard.Reset(); };
	
	const FScopedTransaction Transaction(LOCTEXT("CreateConstraintKey", "Create Constraint Key"));
	constexpr bool bMaintainOffset = true, bUseDefault = true;
	UTickableTransformConstraint* Constraint = TransformConstraintUtil::CreateAndAddFromObjects(
		World, Parent, InParent.Socket, &InChild, NAME_None, InConstraintType, bMaintainOffset, bUseDefault, ValidDependency
		);
	if (!Constraint)
	{
		return false;
	}

	if (const TSharedPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked().Pin())
	{
		// AddConstraintToSequencer force-enables bDynamicOffset before baking compensation keys: the keys are written in
		// constraint-parent space, and only a dynamic-offset constraint feeds those keyed locals back in as its offset.
		const bool bDynamicOffsetBeforeKeying = Constraint->bDynamicOffset;
		FControlRigParameterTrackEditor::AddConstraintToSequencer(Sequencer, Constraint, InOptions);
		// Honor the creation-time choice: the keys stay, but a non-dynamic constraint holds its static offset instead of
		// consuming them. Only covers creation - keying the constraint again re-enables the flag with nothing restoring it.
		Constraint->bDynamicOffset = bDynamicOffsetBeforeKeying;
	}
	else
	{
		FConstraintsManagerController& Controller = FConstraintsManagerController::Get(World);
		Controller.StaticConstraintCreated(Constraint);
	}

	return true;
}
}

FConstraintCreationViewModel::FConstraintCreationViewModel(UControlRig_ConstraintCreationMainOptionsObject* InOptionsObject)
	: OptionsObject(InOptionsObject)
{
	GetConstraintCreationOptions()->OnConstraintTypeEdited().AddRaw(this, &FConstraintCreationViewModel::BroadcastRefreshConstraintOptions);
	
	// In our UX, the dynamic offset property should be enabled by default.
	for (UTickableTransformConstraint* Constraint : FConstraintInfo::GetConfigurableConstraints())
	{
		Constraint->bDynamicOffset = true;
	}
}

FConstraintCreationViewModel::~FConstraintCreationViewModel()
{
	if (UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions())
	{
		Options->OnConstraintTypeEdited().RemoveAll(this);
	}
}

UTickableTransformConstraint* FConstraintCreationViewModel::GetConstraintOptionsObject()
{
	const ETransformConstraintType ConstraintType = GetConstraintCreationOptions()->GetOptions().Type;
	return FConstraintInfo::GetConfigurable(ConstraintType);
}

bool FConstraintCreationViewModel::AreChildrenSet() const
{
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	if (!Options)
	{
		return false;
	}

	return Options->GetOptions().Child.Constrainables.ContainsByPredicate([](const FControlRig_Constrainable& InChild)
	{
		return InChild.GetActor() != nullptr;
	});
}

bool FConstraintCreationViewModel::IsParentSet() const
{
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	return Options && Options->GetOptions().Parent.GetActor() != nullptr;
}

FText FConstraintCreationViewModel::GetChildLabel() const
{
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	if (!Options)
	{
		return FText::GetEmpty();
	}

	TArray<FString> Labels;
	for (const FControlRig_Constrainable& Child : Options->GetOptions().Child.Constrainables)
	{
		const FText Label = CreationPrivate::GetConstrainableLabel(Child);
		if (!Label.IsEmpty())
		{
			Labels.Add(Label.ToString());
		}
	}
	return FText::FromString(FString::Join(Labels, TEXT(", ")));
}

FText FConstraintCreationViewModel::GetParentLabel() const
{
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	return Options ? CreationPrivate::GetConstrainableLabel(Options->GetOptions().Parent) : FText::GetEmpty();
}

bool FConstraintCreationViewModel::CanConstraint(const FConstrainable& InChild) const
{
	// A constraint needs a valid child actor and a parent to constrain it to.
	return InChild.Actor.IsValid() && IsParentSet();
}

bool FConstraintCreationViewModel::CanSwapChildrenAndParent() const
{
	// A swap needs both operands: a parent and at least one child to trade it with.
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	return Options && Options->GetOptions().Parent.GetActor() != nullptr && Options->GetOptions().Child.Num() > 0;
}

void FConstraintCreationViewModel::SwapChildrenAndParent()
{
	UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	if (!Options || !CanSwapChildrenAndParent())
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("SwapChildAndParent", "Swap constraint child and parent"));
	Options->Modify();

	// Children may hold several entries; only the last one trades places with the (single) parent.
	TArray<FControlRig_Constrainable> NewChildren = Options->GetOptions().Child.Constrainables;
	FControlRig_Constrainable NewParent = NewChildren.Last();
	NewChildren.Last() = Options->GetOptions().Parent;
	Options->SetChildrenAndParent(MoveTemp(NewChildren), MoveTemp(NewParent));
}

bool FConstraintCreationViewModel::CanCreateConstraintFromChildren() const
{
	return IsParentSet() && AreChildrenSet();
}

void FConstraintCreationViewModel::CreateConstraintFromChildren()
{
	const UControlRig_ConstraintCreationMainOptionsObject* Options = GetConstraintCreationOptions();
	if (!Options)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("CreateConstraintsKey", "Create Constraints"));
	for (const FControlRig_Constrainable& Child : Options->GetOptions().Child.Constrainables)
	{
		CreateConstraintFromChildActor(Child.GetActor());
	}

	OnConstraintCreatedDelegate.Broadcast();
}

void FConstraintCreationViewModel::CreateConstraint(const FConstrainable& InChild)
{
	CreateConstraintFromChildActor(InChild.Actor.Get());

	OnConstraintCreatedDelegate.Broadcast();
}

void FConstraintCreationViewModel::CreateConstraintFromChildActor(AActor* InChildActor)
{
	const UControlRig_ConstraintCreationMainOptionsObject* OptionsObj = GetConstraintCreationOptions();
	if (!InChildActor || !OptionsObj)
	{
		return;
	}

	const FControlRig_ConstraintCreationMainOptions& Options = OptionsObj->GetOptions();

	// A child may only carry one constraint of a given type, so reject a second one and let the UI warn the user.
	if (UTickableConstraint* ConflictingConstraint = CreationPrivate::FindConstraintOfType(InChildActor, Options.Type))
	{
		FDuplicateConstraintWarning Warning;
		Warning.ChildLabel = FText::FromString(InChildActor->GetActorLabel());
		Warning.ConstraintType = Options.Type;
		Warning.ConflictingConstraint = ConflictingConstraint;
		OnDuplicateConstraintAttemptedDelegate.Broadcast(Warning);
		return;
	}

	CreationPrivate::CreateConstraint(*InChildActor, Options.Parent, Options.Type, Options.SequencerOptions);
}

UControlRig_ConstraintCreationMainOptionsObject* FConstraintCreationViewModel::GetConstraintCreationOptions()
{
	return OptionsObject.Get();
}

const UControlRig_ConstraintCreationMainOptionsObject* FConstraintCreationViewModel::GetConstraintCreationOptions() const
{
	return OptionsObject.Get();
}
}

#undef LOCTEXT_NAMESPACE
