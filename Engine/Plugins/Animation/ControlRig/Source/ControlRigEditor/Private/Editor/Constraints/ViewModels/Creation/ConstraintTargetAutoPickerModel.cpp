// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintTargetAutoPickerModel.h"

#include "ConstraintCreationViewModel.h"
#include "ConstraintsAutoModeViewModel.h"
#include "SelectionOrderViewModel.h"
#include "Editor/Constraints/ConstraintsUtils.h"
#include "Editor/Constraints/Data/Constrainable.h"
#include "Editor/Constraints/Data/ConstraintCreationMainOptionsObject.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "FConstraintTargetAutoPickerModel"

namespace UE::ControlRigEditor
{
namespace Private
{
/** Whether the actor can be used as a constraint target (mirrors the manual picker: needs a root component). */
static bool IsConstrainable(const AActor* InActor)
{
	return InActor && InActor->GetRootComponent();
}

/** Builds a constrainable wrapping the whole actor (no socket), mirroring the manual picker path. */
static FControlRig_Constrainable MakeConstrainable(AActor* InActor)
{
	FControlRig_Constrainable Constrainable;
	Constrainable.SetActor(InActor);
	Constrainable.SetObject(InActor);
	Constrainable.Socket = NAME_None;
	return Constrainable;
}

/** Wraps each actor as a whole-actor constrainable, preserving order. */
static TArray<FControlRig_Constrainable> MakeConstrainables(const TArray<AActor*>& InActors)
{
	TArray<FControlRig_Constrainable> Constrainables;
	Constrainables.Reserve(InActors.Num());
	for (AActor* Actor : InActors)
	{
		Constrainables.Add(MakeConstrainable(Actor));
	}
	return Constrainables;
}

/** The parent is singular: fill it only when exactly one actor is selected, otherwise leave it untouched. */
static void AutoFillParent(UControlRig_ConstraintCreationMainOptionsObject& InOptions, const TArray<AActor*>& InActors)
{
	if (InActors.Num() == 1)
	{
		InOptions.SetParent(MakeConstrainable(InActors[0]));
	}
}

/** Resolves a weak-actor list into the live actors it points at, preserving order (dropping any that were destroyed). */
static TArray<AActor*> ResolveLiveActors(const TArray<TWeakObjectPtr<AActor>>& InActors)
{
	TArray<AActor*> Actors;
	Actors.Reserve(InActors.Num());
	for (const TWeakObjectPtr<AActor>& Tracked : InActors)
	{
		if (AActor* Actor = Tracked.Get())
		{
			Actors.Add(Actor);
		}
	}
	return Actors;
}

/** The children mirror the full selection (cleared when nothing constrainable is selected). */
static void AutoFillChildren(UControlRig_ConstraintCreationMainOptionsObject& InOptions, const TArray<AActor*>& InActors)
{
	InOptions.SetChildren(MakeConstrainables(InActors));
}

namespace AutoFill
{
/** 
 * The base intention last selected becomes the parent:
 * - Sets children when there are no children 
 * - Sets Parent when there is no Parent
 * - When both set, Children becomes previous Parent, and Parent the newly selected.
 */
static void PerformSnakeSelection(UControlRig_ConstraintCreationMainOptionsObject& InOptions, AActor* InSelectedActor)
{
	const FControlRig_ConstraintCreationMainOptions& Options = InOptions.GetOptions();
	const FControlRig_Constrainable NewlySelected = MakeConstrainable(InSelectedActor);

	// Base intention: last selected is always the parent

	// If the user multi-selected children, single selection will only replace the parent
	if (Options.Child.Num() == 0)
	{
		InOptions.SetChildren({ NewlySelected });
	}
	else if (!Options.Parent.IsSet())
	{
		// SetParent pulls the newly selected actor out of the existing children.
		InOptions.SetParent(NewlySelected);
	}
	else
	{
		// Snake: the old parent slides down to be the sole child, the new selection becomes the parent.
		InOptions.SetChildrenAndParent({ Options.Parent }, NewlySelected);
	}
}

/** Handles multi-select and sets Children to the multi-selection. */
static void SetChildrenWithMultiSelect(
	UControlRig_ConstraintCreationMainOptionsObject& InOptions, 
	TArray<TWeakObjectPtr<AActor>>& InCycleOrder, 
	const TArray<AActor*>& InCurrentSelection
	)
{
	const bool bContainsSelection = InCycleOrder.ContainsByPredicate([&InCurrentSelection](const TWeakObjectPtr<AActor>& WeakActor)
	{
		AActor* Actor = WeakActor.Get();
		return InCurrentSelection.Contains(Actor);
	});
	
	// Example: 
	//	1. User shift selects A, B (Children = A, B; Parent={}). 
	//	2. User selects C (Children = A, B; Parent = C). 
	//	3. User shift selects L, M: we want (Children = L, M; Parent = C) not (Children = A, B, L, M; Parent = C).
	if (!bContainsSelection)
	{
		InCycleOrder.Reset();
	}
		
	// Drop destroyed actors, then append newly-selected ones (deselected-but-alive actors are deliberately kept).
	InCycleOrder.RemoveAll([](const TWeakObjectPtr<AActor>& Tracked) { return !Tracked.IsValid(); });
	for (AActor* Actor : InCurrentSelection)
	{
		if (!InCycleOrder.Contains(Actor))
		{
			InCycleOrder.Add(Actor);
		}
	}
		
	// Multi-select is children-only: set the children from the cycle order and clear the parent in one step.
	const TArray<FControlRig_Constrainable> Children = MakeConstrainables(ResolveLiveActors(InCycleOrder));
	InOptions.SetChildrenAndParent(Children, FControlRig_Constrainable());
}

/**
 * Each new selection becomes the parent; the previously selected target becomes the (single) child.
 * Multi-selecting in viewport sets children to your selection.
 */
static void AutoFillCycle(
	UControlRig_ConstraintCreationMainOptionsObject& InOptions, 
	TArray<TWeakObjectPtr<AActor>>& InCycleOrder, 
	const TArray<AActor*>& InCurrentSelection
	)
{
	if (InCurrentSelection.Num() == 1)
	{
		InCycleOrder.Reset();
		PerformSnakeSelection(InOptions, InCurrentSelection[0]);
	}
	// When the user is multi-selecting, always add to children
	else if (InCurrentSelection.Num() > 1)
	{
		SetChildrenWithMultiSelect(InOptions, InCycleOrder, InCurrentSelection);
	}
}
}
}

FConstraintTargetAutoPickerModel::FConstraintTargetAutoPickerModel(
	UControlRig_ConstraintCreationMainOptionsObject* InOptions,
	const TSharedRef<FConstraintsAutoModeViewModel>& InAutoModeViewModel,
	const TSharedRef<FSelectionOrderViewModel>& InSelectionOrderViewModel
	)
	: Options(InOptions)
	, AutoModeViewModel(InAutoModeViewModel)
	, SelectionOrderViewModel(InSelectionOrderViewModel)
{
	// The selection order view model already listens to control / actor selection and coalesces a burst into one
	// begin-frame change notification; re-fill the moded targets whenever it reports a new order.
	SelectionOrderViewModel->OnSelectionOrderChanged().AddRaw(this, &FConstraintTargetAutoPickerModel::OnSelectionOrderChanged);

	AutoModeViewModel->OnAutoModeChanged().AddRaw(this, &FConstraintTargetAutoPickerModel::OnAutoModeChanged);
	InOptions->OnChildrenChanged().AddRaw(this, &FConstraintTargetAutoPickerModel::OnChildrenChanged);
}

FConstraintTargetAutoPickerModel::~FConstraintTargetAutoPickerModel()
{
	SelectionOrderViewModel->OnSelectionOrderChanged().RemoveAll(this);
	AutoModeViewModel->OnAutoModeChanged().RemoveAll(this);
}

void FConstraintTargetAutoPickerModel::OnAutoModeChanged()
{
	UControlRig_ConstraintCreationMainOptionsObject* OptionsObject = Options.Get();
	if (!OptionsObject)
	{
		return;
	}
	
	const FScopedTransaction Transaction(LOCTEXT("AutoModeChanged", "Change constraint auto pick mode"), GUndo && !GIsTransacting);
	OptionsObject->Modify();

	// Switching modes restarts target tracking so the new mode seeds from the current selection only.
	CycleOrder.Reset();

	const TArray<AActor*> CurrentSelection = ConstraintsUtils::GetCurrentSelection().FilterByPredicate(Private::IsConstrainable);
	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Handle the new auto mode below.");
	switch (AutoModeViewModel->GetAutoMode())
	{
	case EConstraintSelectionAutoMode::AutoChild:
	{
		const TArray<FControlRig_Constrainable> Children = Private::MakeConstrainables(CurrentSelection);
		OptionsObject->SetChildrenAndParent(Children, FControlRig_Constrainable());
		break;
	}
	case EConstraintSelectionAutoMode::AutoParent:
	{
		const FControlRig_Constrainable Parent = CurrentSelection.Num() == 1 ? Private::MakeConstrainable(CurrentSelection[0]) : FControlRig_Constrainable();
		OptionsObject->SetChildrenAndParent({}, Parent);
		break;
	}
	default:
		// None / Cycle: clear both targets; Cycle re-fills on the next selection change.
		OptionsObject->SetChildrenAndParent({}, FControlRig_Constrainable());
		break;
	}
}

void FConstraintTargetAutoPickerModel::OnChildrenChanged()
{
	UControlRig_ConstraintCreationMainOptionsObject* OptionsObject = Options.Get();
	if (!OptionsObject || bIsMakingEdit)
	{
		return;
	}

	// The selection order is now owned by the selection order view model (driven by the viewport selection, not the
	// children), so only the Cycle history needs re-seeding from the current children here.
	CycleOrder.Reset();

	for (const FControlRig_Constrainable& Constrainable : OptionsObject->GetOptions().Child.Constrainables)
	{
		if (AActor* Actor = Constrainable.GetActor())
		{
			CycleOrder.Add(Actor);
		}
	}
}

void FConstraintTargetAutoPickerModel::OnSelectionOrderChanged()
{
	// During undo/redo the transaction system restores the options object itself; re-filling here would fight it.
	if (GIsTransacting)
	{
		return;
	}

	RefreshAutoFilledTargets();
}

void FConstraintTargetAutoPickerModel::RefreshAutoFilledTargets()
{
	const EConstraintSelectionAutoMode Mode = AutoModeViewModel->GetAutoMode();
	UControlRig_ConstraintCreationMainOptionsObject* OptionsObject = Options.Get();
	if (Mode == EConstraintSelectionAutoMode::None || !OptionsObject)
	{
		return;
	}

	const TGuardValue<bool> Guard(bIsMakingEdit, true);
	const FScopedTransaction Transaction(LOCTEXT("AutoPick", "Auto pick actors"), GUndo && !GIsTransacting);
	OptionsObject->Modify();

	static_assert(static_cast<int32>(EConstraintSelectionAutoMode::Count) == 4, "Handle the new auto mode below.");
	switch (Mode)
	{
	case EConstraintSelectionAutoMode::AutoChild:
		Private::AutoFillChildren(*OptionsObject, SelectionOrderViewModel->ResolveSelectionOrder());
		break;
	case EConstraintSelectionAutoMode::AutoParent:
		Private::AutoFillParent(*OptionsObject, SelectionOrderViewModel->ResolveSelectionOrder());
		break;
	case EControlRigEditor_ConstraintSelectionAutoMode::Cycle:
		// Cycle keeps its own deselect-preserving history; it reads the raw current selection (in level order).
		Private::AutoFill::AutoFillCycle(*OptionsObject, CycleOrder, ConstraintsUtils::GetCurrentSelection().FilterByPredicate(Private::IsConstrainable));
		break;
	default:
		break;
	}
}
}

#undef LOCTEXT_NAMESPACE
