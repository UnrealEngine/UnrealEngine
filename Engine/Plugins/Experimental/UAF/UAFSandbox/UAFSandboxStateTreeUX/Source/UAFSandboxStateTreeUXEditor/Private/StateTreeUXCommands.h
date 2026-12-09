// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Input/Events.h"
#include "Input/Reply.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

class FStateTreeViewModel;
class SWidget;
class UStateTreeState;

namespace UE::UAF::StateTreeUX::Commands
{
	/** The selected state, else the selected transition's owner, else the centred state, else the Root. */
	UStateTreeState* GetCommandState(FStateTreeViewModel& ViewModel);

	/** A new State, or a Group (a State with a first child), beside State; inside it when State is the Root. */
	UStateTreeState* AddBeside(FStateTreeViewModel& ViewModel, UStateTreeState& State, bool bGroup);

	/** A new State, or a Group (a State with a first child), as the last child of Parent. */
	UStateTreeState* AddChild(FStateTreeViewModel& ViewModel, UStateTreeState& Parent, bool bGroup);

	/** A Group is a state with children, so this adds a first child and keeps every task the state has. */
	void MakeGroup(FStateTreeViewModel& ViewModel, UStateTreeState& State);

	/** Only a childless Unreal Group can become a State; one with children says why not. */
	void MakeState(UStateTreeState& State);

	/** G: State to Group and back, with the same refusals as the menu. */
	void CycleType(FStateTreeViewModel& ViewModel, UStateTreeState& State);

	/** Delete / Backspace: the selected transition if there is one, else the selected states (never the Root). */
	void DeleteSelection(FStateTreeViewModel& ViewModel);

	/** Ctrl+D: duplicates the selected states. */
	void DuplicateSelection(FStateTreeViewModel& ViewModel);

	/** Esc: clears the state and transition selection without moving the State Centric View. */
	void ClearSelection(FStateTreeViewModel& ViewModel);

	/** How a view renames in place and where its pop-ups open; the shared keys call back into it. */
	struct FViewHooks
	{
		TSharedPtr<SWidget> MenuParent;
		TFunction<void(UStateTreeState&)> BeginRename;
		TFunction<void(UStateTreeState&)> AfterAdd;
	};

	/**
	 * The keys every UX tab shares, as the design's one shortcut list: Esc, Delete/Backspace, Enter, F2, N, G, T and
	 * Ctrl+D. Keys pressed with Ctrl, Alt or Cmd are left alone except Ctrl+D, so editor chords still reach the editor.
	 */
	FReply HandleKey(FStateTreeViewModel& ViewModel, const FKeyEvent& KeyEvent, const FViewHooks& Hooks);
}
