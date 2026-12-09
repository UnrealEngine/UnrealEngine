// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXCommands.h"

#include "Containers/Set.h"
#include "Framework/Application/SlateApplication.h"
#include "ScopedTransaction.h"
#include "SStateTreeUXPill.h"
#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeUXSelection.h"
#include "StateTreeViewModel.h"
#include "UAFSandboxStateTreeUXEdits.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UAFSandboxStateTreeUXWidgets.h"

#define LOCTEXT_NAMESPACE "StateTreeUXCommands"

namespace UE::UAF::StateTreeUX::Commands
{
namespace Private
{
	bool HasChildren(const UStateTreeState& State)
	{
		return State.Children.ContainsByPredicate([](const UStateTreeState* Child) { return Child != nullptr; });
	}

	/** Runs Add and returns the child of Parent it created, found by comparing children before and after. */
	UStateTreeState* AddAndFind(UStateTreeState& Parent, TFunctionRef<void()> Add)
	{
		const TArray<TObjectPtr<UStateTreeState>> Before = Parent.Children;
		Add();
		for (UStateTreeState* Child : Parent.Children)
		{
			if (!Before.Contains(Child))
			{
				return Child;
			}
		}
		return nullptr;
	}

	UStateTreeState* GetSelectedState(FStateTreeViewModel& ViewModel)
	{
		UStateTreeState* Selected = ViewModel.GetLastSelectedState();
		return Selected && ViewModel.IsSelected(Selected) ? Selected : nullptr;
	}

	void GatherNames(const UStateTreeState& State, TSet<FName>& OutNames)
	{
		OutNames.Add(State.Name);
		for (const UStateTreeState* Child : State.Children)
		{
			if (Child)
			{
				GatherNames(*Child, OutNames);
			}
		}
	}

	/** "Base", or "Base 2", "Base 3"... whichever no state in the tree has yet. */
	FName MakeUniqueStateName(FStateTreeViewModel& ViewModel, const FString& Base)
	{
		TSet<FName> Names;
		TArray<TWeakObjectPtr<UStateTreeState>> SubTrees;
		ViewModel.GetSubTrees(SubTrees);
		for (const TWeakObjectPtr<UStateTreeState>& SubTree : SubTrees)
		{
			if (const UStateTreeState* Root = SubTree.Get())
			{
				GatherNames(*Root, Names);
			}
		}
		if (!Names.Contains(FName(*Base)))
		{
			return FName(*Base);
		}
		for (int32 Suffix = 2; ; ++Suffix)
		{
			const FName Candidate(*FString::Printf(TEXT("%s %d"), *Base, Suffix));
			if (!Names.Contains(Candidate))
			{
				return Candidate;
			}
		}
	}

	/** A duplicate of "Idle 2" is "Idle 3", not "Idle 2 2". */
	FString GetNameStem(const FString& Name)
	{
		int32 SpaceIndex = INDEX_NONE;
		if (Name.FindLastChar(TEXT(' '), SpaceIndex) && SpaceIndex + 1 < Name.Len() && Name.Mid(SpaceIndex + 1).IsNumeric())
		{
			return Name.Left(SpaceIndex);
		}
		return Name;
	}

	/** A new Group reads "New Group" rather than the "New State" the view model gives every add. */
	void NameNewGroup(FStateTreeViewModel& ViewModel, UStateTreeState& Group)
	{
		const FName GroupName = MakeUniqueStateName(ViewModel, TEXT("New Group"));
		ViewModel.RenameState(&Group, GroupName);
	}
}

UStateTreeState* GetCommandState(FStateTreeViewModel& ViewModel)
{
	const UStateTree* StateTree = ViewModel.GetStateTree();
	if (StateTree && TransitionSelection::HasSelection(*StateTree))
	{
		if (UStateTreeState* Owner = TransitionSelection::GetOwner(*StateTree))
		{
			return Owner;
		}
	}
	if (UStateTreeState* Selected = Private::GetSelectedState(ViewModel))
	{
		return Selected;
	}
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	if (UStateTreeState* Centred = ViewModel.GetViewState())
	{
		return Centred;
	}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	TArray<TWeakObjectPtr<UStateTreeState>> SubTrees;
	ViewModel.GetSubTrees(SubTrees);
	return SubTrees.IsEmpty() ? nullptr : SubTrees[0].Get();
}

UStateTreeState* AddChild(FStateTreeViewModel& ViewModel, UStateTreeState& Parent, bool bGroup)
{
	// The new state and, for a Group, its first child are one undo step
	const FScopedTransaction Transaction(bGroup ? LOCTEXT("AddGroupTransaction", "Add Group") : LOCTEXT("AddStateTransaction", "Add State"));
	UStateTreeState* NewState = Private::AddAndFind(Parent, [&ViewModel, &Parent]() { ViewModel.AddChildState(&Parent); });
	if (NewState && bGroup)
	{
		Private::NameNewGroup(ViewModel, *NewState);
		Private::AddAndFind(*NewState, [&ViewModel, NewState]() { ViewModel.AddChildState(NewState); });
	}
	if (NewState)
	{
		SelectState(ViewModel, NewState);
	}
	return NewState;
}

UStateTreeState* AddBeside(FStateTreeViewModel& ViewModel, UStateTreeState& State, bool bGroup)
{
	if (State.Parent == nullptr)
	{
		return AddChild(ViewModel, State, bGroup);
	}

	const FScopedTransaction Transaction(bGroup ? LOCTEXT("AddGroupTransaction", "Add Group") : LOCTEXT("AddStateTransaction", "Add State"));
	UStateTreeState* NewState = Private::AddAndFind(*State.Parent, [&ViewModel, &State]() { ViewModel.AddState(&State); });
	if (NewState && bGroup)
	{
		Private::NameNewGroup(ViewModel, *NewState);
		Private::AddAndFind(*NewState, [&ViewModel, NewState]() { ViewModel.AddChildState(NewState); });
	}
	if (NewState)
	{
		SelectState(ViewModel, NewState);
	}
	return NewState;
}

void MakeGroup(FStateTreeViewModel& ViewModel, UStateTreeState& State)
{
	if (GetStateKind(State) != EStateKind::State)
	{
		return;
	}
	{
		const FScopedTransaction Transaction(LOCTEXT("MakeGroupTransaction", "Make Group"));
		Private::AddAndFind(State, [&ViewModel, &State]() { ViewModel.AddChildState(&State); });
	}
	SelectState(ViewModel, &State);
	ShowToast(FText::Format(LOCTEXT("MadeGroup", "{0} is now a Group, with a first state inside it. Its tasks stay."), FText::FromName(State.Name)));
}

void MakeState(UStateTreeState& State)
{
	if (Private::HasChildren(State))
	{
		ShowToast(FText::Format(LOCTEXT("TypeRefusal", "{0} has {1} child {1}|plural(one=state,other=states) {2} a State holds none. Move them out first."), FText::FromName(State.Name), State.Children.Num(), MakeGlyph(0x2014)));
		return;
	}
	// Only an Unreal Group with no children reaches here; turning it back into a State loses nothing
	if (Edits::SetStateType(State, EStateTreeStateType::State) != INDEX_NONE)
	{
		ShowToast(FText::Format(LOCTEXT("MadeState", "{0} is now a State."), FText::FromName(State.Name)));
	}
}

void CycleType(FStateTreeViewModel& ViewModel, UStateTreeState& State)
{
	if (State.Parent == nullptr)
	{
		ShowToast(FText::Format(LOCTEXT("RootType", "Root is the tree root {0} its type is fixed."), MakeGlyph(0x2014)));
		return;
	}
	if (GetStateKind(State) == EStateKind::Group)
	{
		MakeState(State);
	}
	else
	{
		MakeGroup(ViewModel, State);
	}
}

void DeleteSelection(FStateTreeViewModel& ViewModel)
{
	const UStateTree* StateTree = ViewModel.GetStateTree();
	if (StateTree && TransitionSelection::HasSelection(*StateTree))
	{
		UStateTreeState* Owner = TransitionSelection::GetOwner(*StateTree);
		const FGuid TransitionID = TransitionSelection::GetSelected(*StateTree);
		TransitionSelection::Clear(*StateTree);
		if (Owner)
		{
			Edits::RemoveTransition(ViewModel, *Owner, TransitionID);
		}
		return;
	}

	UStateTreeState* Selected = Private::GetSelectedState(ViewModel);
	if (Selected == nullptr)
	{
		return;
	}
	if (Selected->Parent == nullptr)
	{
		ShowToast(LOCTEXT("RootDelete", "The Root state cannot be deleted."));
		return;
	}
	ViewModel.RemoveSelectedStates();
}

void DuplicateSelection(FStateTreeViewModel& ViewModel)
{
	// A selected transition keeps its owner selected in the view model, which must not be duplicated in its place
	if (const UStateTree* StateTree = ViewModel.GetStateTree(); StateTree && TransitionSelection::HasSelection(*StateTree))
	{
		ShowToast(LOCTEXT("TransitionDuplicate", "Transitions cannot be duplicated. Pick a state to duplicate."));
		return;
	}

	UStateTreeState* Selected = Private::GetSelectedState(ViewModel);
	if (Selected == nullptr || Selected->Parent == nullptr)
	{
		ShowToast(LOCTEXT("PickToDuplicate", "Pick a non-root state to duplicate."));
		return;
	}

	// The copy and its "Idle 2" name are one undo step
	const FScopedTransaction Transaction(LOCTEXT("DuplicateTransaction", "Duplicate State"));
	UStateTreeState& Parent = *Selected->Parent;
	const FString Stem = Private::GetNameStem(Selected->Name.ToString());
	if (UStateTreeState* Copy = Private::AddAndFind(Parent, [&ViewModel]() { ViewModel.DuplicateSelectedStates(); }))
	{
		ViewModel.RenameState(Copy, Private::MakeUniqueStateName(ViewModel, Stem));
		SelectState(ViewModel, Copy);
	}
}

void ClearSelection(FStateTreeViewModel& ViewModel)
{
	if (const UStateTree* StateTree = ViewModel.GetStateTree())
	{
		TransitionSelection::Clear(*StateTree);
	}
	FStateTreeViewModel::FSelectInfo SelectInfo;
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
	SelectInfo.bSkipUpdatingViewState = true;
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	ViewModel.SetSelection(TArray<TWeakObjectPtr<UStateTreeState>>(), SelectInfo);
}

FReply HandleKey(FStateTreeViewModel& ViewModel, const FKeyEvent& KeyEvent, const FViewHooks& Hooks)
{
	// Keys the text field leaves unhandled bubble up here, and Backspace or N must not edit the tree mid-typing
	if (const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget())
	{
		const FName FocusedType = Focused->GetType();
		if (FocusedType == TEXT("SEditableText") || FocusedType == TEXT("SMultiLineEditableText"))
		{
			return FReply::Unhandled();
		}
	}

	const FKey Key = KeyEvent.GetKey();
	const bool bChord = KeyEvent.IsControlDown() || KeyEvent.IsAltDown() || KeyEvent.IsCommandDown();
	if (Key == EKeys::D && KeyEvent.IsControlDown() && !KeyEvent.IsAltDown())
	{
		DuplicateSelection(ViewModel);
		return FReply::Handled();
	}
	if (bChord)
	{
		return FReply::Unhandled();
	}

	UStateTreeState* Command = GetCommandState(ViewModel);
	if (Key == EKeys::Escape)
	{
		ClearSelection(ViewModel);
		return FReply::Handled();
	}
	if (Key == EKeys::Delete || Key == EKeys::BackSpace)
	{
		DeleteSelection(ViewModel);
		return FReply::Handled();
	}
	if (Key == EKeys::Enter && Command)
	{
		CentreOnState(ViewModel, Command);
		return FReply::Handled();
	}
	if (Key == EKeys::F2 && Command && Hooks.BeginRename)
	{
		Hooks.BeginRename(*Command);
		return FReply::Handled();
	}
	if (Key == EKeys::N && Command)
	{
		if (UStateTreeState* NewState = AddBeside(ViewModel, *Command, false))
		{
			if (Hooks.AfterAdd)
			{
				Hooks.AfterAdd(*NewState);
			}
		}
		return FReply::Handled();
	}
	if (Key == EKeys::G && Command)
	{
		CycleType(ViewModel, *Command);
		return FReply::Handled();
	}
	if (Key == EKeys::T && Command && Hooks.MenuParent.IsValid())
	{
		Edits::OpenNewTransitionPicker(Hooks.MenuParent.ToSharedRef(), ViewModel, *Command, true);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
}

#undef LOCTEXT_NAMESPACE
