// Copyright Epic Games, Inc. All Rights Reserved.

#include "ConstraintsListViewModel.h"

#include "Components/SceneComponent.h"
#include "ConstraintChannel.h"
#include "ConstraintListItem.h"
#include "Constraints/ControlRigTransformableHandle.h"
#include "Constraints/MovieSceneConstraintChannelHelper.h"
#include "Constraints/TransformConstraintChannelInterface.h"
#include "ConstraintsActor.h"
#include "ConstraintsManager.h"
#include "ControlRig.h"
#include "EditMode/ControlRigEditMode.h"
#include "EditMode/Models/RigSelectionViewModel.h"
#include "Editor.h"
#include "Editor/Constraints/ConstraintsUtils.h"
#include "Editor/Constraints/SConstraintsWidget.h"
#include "GameFramework/Actor.h"
#include "ISequencer.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyController.h"
#include "ScopedTransaction.h"
#include "Sections/MovieSceneConstrainedSection.h"
#include "Sequencer/EditModeAnimationUtil.h"
#include "Transform/TransformConstraint.h"
#include "Transform/TransformConstraintUtil.h"
#include "Transform/TransformableHandle.h"

#define LOCTEXT_NAMESPACE "ConstraintsListViewModel"

namespace UE::ControlRigEditor
{
namespace Private
{
constexpr bool bSortConstraints = true;

/** Drops any constraint that is no longer valid. */
static void RemoveInvalidConstraints(TArray<TWeakObjectPtr<UTickableConstraint>>& InOutConstraints)
{
	InOutConstraints.RemoveAll([](const TWeakObjectPtr<UTickableConstraint>& Constraint)
	{
		return Constraint.Get() == nullptr || !Constraint->IsValid();
	});
}

/** Constraints affecting the current selection (or the static constraints of a selected constraints actor). */
static TArray<TWeakObjectPtr<UTickableConstraint>> GetSelectedConstraints(UWorld* InWorld, const TArray<AActor*>& InSelection)
{
	const bool bIsConstraintsActor = InSelection.Num() == 1 && InSelection[0]->IsA<AConstraintsActor>();
	if (bIsConstraintsActor)
	{
		return FConstraintsManagerController::Get(InWorld).GetStaticConstraints(bSortConstraints);
	}

	TArray<TWeakObjectPtr<UTickableConstraint>> Constraints;
	for (const AActor* Actor : InSelection)
	{
		UE::TransformConstraintUtil::GetParentConstraints(InWorld, Actor, Constraints);
	}
	RemoveInvalidConstraints(Constraints);
	return Constraints;
}

/** Constraints that live in the currently focused level sequence. */
static TArray<TWeakObjectPtr<UTickableConstraint>> GetLevelSequenceConstraints(UWorld* InWorld)
{
	const TWeakPtr<ISequencer> WeakSequencer = ConstraintsUtils::GetSequencerChecked();
	if (!WeakSequencer.IsValid())
	{
		return {};
	}

	const UMovieScene* MovieScene = WeakSequencer.Pin()->GetFocusedMovieSceneSequence()->GetMovieScene();
	TArray<TWeakObjectPtr<UTickableConstraint>> Constraints = FConstraintsManagerController::Get(InWorld).GetAllConstraints(bSortConstraints);
	Constraints.RemoveAll([MovieScene](const TWeakObjectPtr<UTickableConstraint>& Constraint)
	{
		const UMovieScene* OuterMovieScene = Constraint.Get() ? Constraint->GetTypedOuter<UMovieScene>() : nullptr;
		return OuterMovieScene != MovieScene;
	});
	return Constraints;
}

/** All currently valid constraints. */
static TArray<TWeakObjectPtr<UTickableConstraint>> GetValidConstraints(UWorld* InWorld)
{
	TArray<TWeakObjectPtr<UTickableConstraint>> Constraints = FConstraintsManagerController::Get(InWorld).GetAllConstraints(bSortConstraints);
	RemoveInvalidConstraints(Constraints);
	return Constraints;
}

/** Every constraint known to the manager. */
static TArray<TWeakObjectPtr<UTickableConstraint>> GetAllConstraints(UWorld* InWorld)
{
	return FConstraintsManagerController::Get(InWorld).GetAllConstraints(bSortConstraints);
}

/** Gathers the constraints to display for the given show-constraints mode. */
static TArray<TWeakObjectPtr<UTickableConstraint>> GatherConstraintsForMode(EShowConstraints InShowConstraints, UWorld* InWorld)
{
	static_assert(static_cast<int32>(EShowConstraints::Count) == 4, "Update this location.");
	switch (InShowConstraints)
	{
		case EShowConstraints::ShowSelected:		return GetSelectedConstraints(InWorld, ConstraintsUtils::GetCurrentSelection());
		case EShowConstraints::ShowLevelSequence:	return GetLevelSequenceConstraints(InWorld);
		case EShowConstraints::ShowValid:			return GetValidConstraints(InWorld);
		case EShowConstraints::ShowAll:				return GetAllConstraints(InWorld);
		default: checkNoEntry();
	}
	return {};
}

/** Rebuilds the given item list from the supplied constraints. */
static void BuildListItems(TArray<TSharedPtr<FConstraintListItem>>& OutListItems, const TArray<TWeakObjectPtr<UTickableConstraint>>& InConstraints)
{
	OutListItems.Reset();

	for (const TWeakObjectPtr<UTickableConstraint>& Constraint : InConstraints)
	{
		if (!Constraint.IsValid())
		{
			continue;
		}

		const int8 Type = FConstraintInfo::GetType(Constraint->GetClass());
		OutListItems.Emplace(FConstraintListItem::Make(Constraint.Get(), static_cast<ETransformConstraintType>(Type)));
	}
}

/**
 * Selects the control InHandle points at through the rig hierarchy. Adds to the rig's current selection when
 * bAddToSelection, otherwise replaces it. Returns false (so the caller can fall back to actor selection) when InHandle
 * is not a control handle or its control rig is unresolved.
 */
static bool SelectControlForHandle(const UTransformableHandle* InHandle, bool bAddToSelection)
{
	const UTransformableControlHandle* ControlHandle = Cast<UTransformableControlHandle>(InHandle);
	UControlRig* ControlRig = ControlHandle ? ControlHandle->ControlRig.Get() : nullptr;
	URigHierarchy* Hierarchy = ControlRig ? ControlRig->GetHierarchy() : nullptr;
	URigHierarchyController* Controller = Hierarchy ? Hierarchy->GetController() : nullptr;
	if (!Controller)
	{
		return false;
	}

	const FRigElementKey ControlKey(ControlHandle->ControlName, ERigElementType::Control);
	constexpr bool bSelect = true;
	Controller->SelectElement(ControlKey, bSelect, /*bClearSelection*/!bAddToSelection);
	return true;
}

/** Selects the actor owning the component InHandle points at. Adds to the viewport selection when bAddToSelection, otherwise replaces it. */
static void SelectActorForHandle(const UTransformableHandle* InHandle, bool bAddToSelection)
{
	const USceneComponent* Component = Cast<USceneComponent>(InHandle->GetTarget().Get());
	AActor* Owner = Component ? Component->GetOwner() : nullptr;
	if (!Owner || !GEditor)
	{
		return;
	}
	
	constexpr bool bInSelected = true, bNotify = true, bSelectEvenIfHidden = true;
	GEditor->SelectActor(Owner, bInSelected, bNotify, bSelectEvenIfHidden);
}

/**
 * Selects the target InHandle points at, adding to (bAddToSelection) or replacing the current selection. Control rig
 * controls are not actors, so they are selected through the rig hierarchy; any other handle resolves to a scene
 * component whose owning actor is selected.
 */
static void SelectHandleTargetInViewport(FControlRigEditMode& InEditMode, const UTransformableHandle* InHandle, bool bAddToSelection)
{
	const FScopedTransaction Transaction(LOCTEXT("SelectConstraint", "Select Constraint"));
	
	if (!bAddToSelection)
	{
		constexpr bool bNoteSelectionChange = false, bDeselectBSPSurfs = true;
		GEditor->SelectNone(bNoteSelectionChange, bDeselectBSPSurfs);
		// Control rig controls are not affected by SelectNone 
		InEditMode.ClearRigElementSelection(FControlRigEditMode::ValidControlTypeMask());
	}

	if (!InHandle || SelectControlForHandle(InHandle, bAddToSelection))
	{
		return;
	}

	SelectActorForHandle(InHandle, bAddToSelection);
}

/** The transform constraint backing InItem when compensation applies to it, nullptr otherwise. */
static UTickableTransformConstraint* GetCompensatableConstraint(const TSharedPtr<FConstraintListItem>& InItem)
{
	UTickableTransformConstraint* Constraint = InItem.IsValid() ? Cast<UTickableTransformConstraint>(InItem->Constraint.Get()) : nullptr;
	// Look-at constraints have no offset to compensate; compensation only applies to dynamic-offset constraints.
	const bool bCanCompensate = Constraint
		&& Constraint->GetClass() != UTickableLookAtConstraint::StaticClass()
		&& Constraint->bDynamicOffset;
	return bCanCompensate ? Constraint : nullptr;
}

/** Compensates every item that supports it at InOptionalTime, or at all of its keys when the time is unset. */
static void CompensateItems(
	const TSharedPtr<ISequencer>& InSequencer,
	TConstArrayView<TSharedPtr<FConstraintListItem>> InItems,
	const TOptional<FFrameNumber>& InOptionalTime
	)
{
	constexpr bool bCompensatePreviousTick = true;
	for (const TSharedPtr<FConstraintListItem>& Item : InItems)
	{
		if (const UTickableTransformConstraint* Constraint = GetCompensatableConstraint(Item))
		{
			FMovieSceneConstraintChannelHelper::Compensate(InSequencer, Constraint, InOptionalTime, bCompensatePreviousTick);
		}
	}
}
}

FConstraintsListViewModel::FConstraintsListViewModel(FControlRigEditMode& InEditMode, const TSharedRef<FRigSelectionViewModel>& InSelectionViewModel)
	: EditMode(InEditMode)
	, SelectionViewModel(InSelectionViewModel)
{
	FConstraintsManagerController::GetNotifyDelegate().AddRaw(this, &FConstraintsListViewModel::OnConstraintsManagerNotify);

	// ShowSelected lists the constraints on the current selection, so it must rebuild when that selection changes.
	// Control rig controls are temporary editor actors absent from the level editor's selection, so listen to both the
	// control selection (controls) and the level editor's actor selection (everything else).
	SelectionViewModel->OnControlSelected().AddRaw(this, &FConstraintsListViewModel::OnControlSelected);

	FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditor.OnActorSelectionChanged().AddRaw(this, &FConstraintsListViewModel::OnActorSelectionChanged);

	RequestRefreshListAtEndOfFrame();
}

FConstraintsListViewModel::~FConstraintsListViewModel()
{
	FConstraintsManagerController::GetNotifyDelegate().RemoveAll(this);

	SelectionViewModel->OnControlSelected().RemoveAll(this);

	if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
	{
		LevelEditor->OnActorSelectionChanged().RemoveAll(this);
	}

	if (RefreshOnEndFrameHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(RefreshOnEndFrameHandle);
		RefreshOnEndFrameHandle.Reset();
	}
}

void FConstraintsListViewModel::OnConstraintsManagerNotify(EConstraintsManagerNotifyType InNotifyType, UObject* InObject)
{
	switch (InNotifyType)
	{
		case EConstraintsManagerNotifyType::ConstraintAdded:
			// Accumulate the newly created constraints so all of them (e.g. one per child) are selected once the list rebuilds.
			if (UTickableConstraint* AddedConstraint = Cast<UTickableConstraint>(InObject))
			{
				ConstraintsToSelect.AddUnique(AddedConstraint);
			}
			RequestRefreshListAtEndOfFrame();
			break;
		case EConstraintsManagerNotifyType::ConstraintRemoved:
		case EConstraintsManagerNotifyType::ConstraintRemovedWithCompensation:
		case EConstraintsManagerNotifyType::ManagerUpdated:
		case EConstraintsManagerNotifyType::GraphUpdated:
			RequestRefreshListAtEndOfFrame();
			break;
		default:
			break;
	}
}

FText FConstraintsListViewModel::GetShowConstraintsText(EShowConstraints InShowConstraints) const
{
	static_assert(static_cast<int32>(EShowConstraints::Count) == 4, "Update this location.");
	switch (InShowConstraints)
	{
		case EShowConstraints::ShowSelected:		return LOCTEXT("Selected", "Selected");
		case EShowConstraints::ShowLevelSequence:	return LOCTEXT("LevelSequence", "Level Sequence");
		case EShowConstraints::ShowValid:			return LOCTEXT("Current", "Current");
		case EShowConstraints::ShowAll:				return LOCTEXT("All", "All");
		default: checkNoEntry();
	}
	return FText::GetEmpty();
}

FText FConstraintsListViewModel::GetShowConstraintsTooltip(EShowConstraints InShowConstraints) const
{
	static_assert(static_cast<int32>(EShowConstraints::Count) == 4, "Update this location.");
	switch (InShowConstraints)
	{
		case EShowConstraints::ShowSelected:		return LOCTEXT("SelectedTooltip", "Show constrained, selected items: items selected that are the child of a constraint.");
		case EShowConstraints::ShowLevelSequence:	return LOCTEXT("LevelSequenceTooltip", "Show constraints on active level sequence");
		case EShowConstraints::ShowValid:			return LOCTEXT("CurrentTooltip", "Show constraints that are current in level sequences or static");
		case EShowConstraints::ShowAll:				return LOCTEXT("AllTooltip", "Show all constraints");
		default: checkNoEntry();
	}
	return FText::GetEmpty();
}

void FConstraintsListViewModel::RequestRefreshListIfShowingSelected()
{
	if (ShowConstraints == EShowConstraints::ShowSelected)
	{
		RequestRefreshListAtEndOfFrame();
	}
}

void FConstraintsListViewModel::RequestRefreshListAtEndOfFrame()
{
	// Coalesce repeated requests (e.g. a burst of constraint notifications) into a single end-of-frame rebuild.
	if (RefreshOnEndFrameHandle.IsValid())
	{
		return;
	}

	RefreshOnEndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FConstraintsListViewModel::RefreshList);
}

void FConstraintsListViewModel::RefreshList()
{
	using namespace Private;

	FCoreDelegates::OnEndFrame.Remove(RefreshOnEndFrameHandle);
	RefreshOnEndFrameHandle.Reset();

	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	BuildListItems(ListItems, World ? GatherConstraintsForMode(ShowConstraints, World) : TArray<TWeakObjectPtr<UTickableConstraint>>());

	OnListChangedDelegate.Broadcast();

	// The pending selection (if any) was just applied during the broadcast; it should not persist into later refreshes.
	ConstraintsToSelect.Reset();
}

TArray<TSharedPtr<FConstraintListItem>> FConstraintsListViewModel::GetItemsToSelect() const
{
	TArray<TSharedPtr<FConstraintListItem>> ItemsToSelect;
	for (const TSharedPtr<FConstraintListItem>& Item : ListItems)
	{
		if (Item.IsValid() && ConstraintsToSelect.Contains(Item->Constraint))
		{
			ItemsToSelect.Add(Item);
		}
	}
	return ItemsToSelect;
}

void FConstraintsListViewModel::SelectItem(UTickableConstraint* InConstraint)
{
	if (!InConstraint)
	{
		return;
	}

	const TWeakObjectPtr<UTickableConstraint> Constraint(InConstraint);
	SelectItems(MakeArrayView(&Constraint, 1));

	// Mirror the requested selection to listeners (e.g. the visualization), matching the view-driven selection path.
	NotifySelectionChange(MakeArrayView(&Constraint, 1));
}

void FConstraintsListViewModel::SelectItems(TConstArrayView<TWeakObjectPtr<UTickableConstraint>> InConstraints)
{
	// The list only holds the constraints allowed by the current filter, so reveal everything when any is hidden.
	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (World)
	{
		const TArray<TWeakObjectPtr<UTickableConstraint>> VisibleConstraints = Private::GatherConstraintsForMode(ShowConstraints, World);
		const bool bAnyFilteredOut = InConstraints.ContainsByPredicate(
			[&VisibleConstraints](const TWeakObjectPtr<UTickableConstraint>& InCandidate)
			{
				return InCandidate.IsValid() && !VisibleConstraints.Contains(InCandidate);
			});
		if (bAnyFilteredOut)
		{
			// Schedules an end-of-frame rebuild whose OnListChanged broadcast applies the selection below.
			SetShowConstraints(EShowConstraints::ShowAll);
		}
	}

	ConstraintsToSelect.Reset();
	ConstraintsToSelect.Append(InConstraints.GetData(), InConstraints.Num());

	// Apply the selection now for the already-visible case; the rebuild (if any) re-broadcasts and applies it then.
	OnListChangedDelegate.Broadcast();
}

void FConstraintsListViewModel::NotifySelectionChange(TConstArrayView<TWeakObjectPtr<UTickableConstraint>> InSelectedConstraints)
{
	OnSelectionChangedDelegate.Broadcast(InSelectedConstraints);
}

void FConstraintsListViewModel::MoveConstraintToIndex(const TSharedPtr<FConstraintListItem>& InItem, int32 InIndex)
{
	const int32 CurrentIndex = ListItems.IndexOfByKey(InItem);
	if (CurrentIndex == INDEX_NONE)
	{
		return;
	}

	int32 TargetIndex = FMath::Clamp(InIndex, 0, ListItems.Num());
	// The drop index is expressed in the pre-move list, so account for the gap the item leaves behind.
	if (CurrentIndex < TargetIndex)
	{
		--TargetIndex;
	}
	TargetIndex = FMath::Clamp(TargetIndex, 0, ListItems.Num() - 1);

	// Walk the item one adjacent slot at a time. Each step is a single tick-order swap, which keeps the constraint dependency chain consistent.
	for (int32 Index = CurrentIndex; Index > TargetIndex; --Index)
	{
		MoveUp(Index);
	}
	for (int32 Index = CurrentIndex; Index < TargetIndex; ++Index)
	{
		MoveDown(Index);
	}

	// Keep the moved constraint selected so the user can see what they just reordered.
	ConstraintsToSelect = { InItem->Constraint };

	OnListChangedDelegate.Broadcast();
}

void FConstraintsListViewModel::DeleteConstraints(TConstArrayView<TSharedPtr<FConstraintListItem>> InItems)
{
	const FScopedTransaction Transaction(LOCTEXT("RemoveConstraint", "Remove Constraint"));
	for (const TSharedPtr<FConstraintListItem>& Item : InItems)
	{
		UTickableConstraint* Constraint = Item ? Item->Constraint.Get() : nullptr;
		if (!Constraint)
		{
			return;
		}

		UWorld* World = ConstraintsUtils::GetCurrentWorld();
		if (!World)
		{
			return;
		}

		// RemoveConstraint broadcasts a ConstraintRemoved notification, which schedules the list refresh.
		FConstraintsManagerController::Get(World).RemoveConstraint(Constraint);
	}
}

void FConstraintsListViewModel::SelectChildInViewport(const TSharedRef<FConstraintListItem>& InItem, bool bAddToSelection) const
{
	const UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InItem->Constraint.Get());
	Private::SelectHandleTargetInViewport(EditMode, Constraint ? Constraint->ChildTRSHandle : nullptr, bAddToSelection);
}

void FConstraintsListViewModel::SelectParentInViewport(const TSharedRef<FConstraintListItem>& InItem, bool bAddToSelection) const
{
	const UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InItem->Constraint.Get());
	Private::SelectHandleTargetInViewport(EditMode, Constraint ? Constraint->ParentTRSHandle : nullptr, bAddToSelection);
}

bool FConstraintsListViewModel::CanAddToggleConstraintKey() const
{
	const TWeakPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked();
	return Sequencer.IsValid();
}

void FConstraintsListViewModel::AddToggleConstraintKey(const TSharedPtr<FConstraintListItem>& InItem) const
{
	const TSharedPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked().Pin();
	if (!Sequencer)
	{
		return;
	}
	
	if (UTickableTransformConstraint* TransformConstraint = Cast<UTickableTransformConstraint>(InItem->Constraint.Get()))
	{
		const FScopedTransaction Transaction(LOCTEXT("CreateConstraintKey", "Create Constraint Key"));
		FMovieSceneConstraintChannelHelper::SmartConstraintKey(Sequencer, TransformConstraint, TOptional<bool>(), TOptional<FFrameNumber>());
	}
}

bool FConstraintsListViewModel::IsConstraintKeyed(const TSharedPtr<FConstraintListItem>& InItem) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FConstraintsListViewModel::IsConstraintKeyed);
	
	const TSharedPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked().Pin();
	if (!Sequencer || !InItem.IsValid())
	{
		return false;
	}

	UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(InItem->Constraint.Get());
	if (!Constraint || !Constraint->ChildTRSHandle)
	{
		return false;
	}

	// The constraint's active state over time is stored in a bool channel on the child handle's constraint section,
	// keyed by the constraint's GUID. "Keyed" means that channel exists and holds at least one key.
	ITransformConstraintChannelInterface* Interface =
		FConstraintChannelInterfaceRegistry::Get().FindConstraintChannelInterface(Constraint->ChildTRSHandle->GetClass());
	if (!Interface)
	{
		return false;
	}

	UMovieSceneSection* Section = Interface->GetHandleConstraintSection(Constraint->ChildTRSHandle, Sequencer);
	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(Section);
	if (!ConstrainedSection)
	{
		return false;
	}

	const FConstraintAndActiveChannel* Channel = ConstrainedSection->GetConstraintChannel(Constraint->ConstraintID);
	return Channel && Channel->ActiveChannel.GetNumKeys() > 0;
}

bool FConstraintsListViewModel::CanCompensate(TConstArrayView<TSharedPtr<FConstraintListItem>> InItems) const
{
	if (!ConstraintsUtils::GetSequencerChecked().IsValid())
	{
		return false;
	}

	return InItems.ContainsByPredicate([](const TSharedPtr<FConstraintListItem>& InItem)
	{
		return Private::GetCompensatableConstraint(InItem) != nullptr;
	});
}

void FConstraintsListViewModel::CompensateKey(TConstArrayView<TSharedPtr<FConstraintListItem>> InItems) const
{
	const TSharedPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked().Pin();
	if (!Sequencer)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("CompensateConstraintKey", "Compensate Constraint Key"));

	// Compensate at the current sequencer time.
	const FFrameRate TickResolution = Sequencer->GetFocusedTickResolution();
	const FFrameNumber Time = Sequencer->GetLocalTime().ConvertTo(TickResolution).GetFrame();
	Private::CompensateItems(Sequencer, InItems, TOptional<FFrameNumber>(Time));
}

void FConstraintsListViewModel::CompensateAllKeys(TConstArrayView<TSharedPtr<FConstraintListItem>> InItems) const
{
	const TSharedPtr<ISequencer> Sequencer = ConstraintsUtils::GetSequencerChecked().Pin();
	if (!Sequencer)
	{
		return;
	}

	const FScopedTransaction Transaction(LOCTEXT("CompensateAllConstraintKeys", "Compensate All Constraint Keys"));

	// No time means compensate every key.
	Private::CompensateItems(Sequencer, InItems, TOptional<FFrameNumber>());
}

void FConstraintsListViewModel::MoveUp(int32 InIndex)
{
	if (InIndex <= 0 || InIndex >= ListItems.Num())
	{
		return;
	}

	// The item at InIndex needs to tick before the item currently above it.
	SetTickDependency(ListItems[InIndex], ListItems[InIndex - 1]);
	ListItems.Swap(InIndex, InIndex - 1);
}

void FConstraintsListViewModel::MoveDown(int32 InIndex)
{
	if (InIndex < 0 || InIndex + 1 >= ListItems.Num())
	{
		return;
	}

	// The item currently below InIndex needs to tick before it.
	SetTickDependency(ListItems[InIndex + 1], ListItems[InIndex]);
	ListItems.Swap(InIndex, InIndex + 1);
}

void FConstraintsListViewModel::SetTickDependency(const TSharedPtr<FConstraintListItem>& InTicksBefore, const TSharedPtr<FConstraintListItem>& InTicksAfter) const
{
	if (!InTicksBefore.IsValid() || !InTicksAfter.IsValid())
	{
		return;
	}

	UWorld* World = ConstraintsUtils::GetCurrentWorld();
	if (!IsValid(World))
	{
		return;
	}

	FConstraintsManagerController::Get(World).SetConstraintsDependencies(InTicksBefore->GetName(), InTicksAfter->GetName());
}
}

#undef LOCTEXT_NAMESPACE