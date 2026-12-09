// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Misc/Guid.h"
#include "UObject/WeakObjectPtr.h"

class FStateTreeViewModel;
class UStateTreeState;

namespace UE::UAF::StateTreeUX
{
	/** A state pill being dragged: onto a lane it makes a transition, onto an OUT row it retargets it. */
	class FStateDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FStateDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FStateDragDropOp> New(UStateTreeState& InState);

		TWeakObjectPtr<UStateTreeState> State;
	};

	/** True for our state pills and for state rows dragged from the stock State Tree view. */
	bool IsStateDrag(const FDragDropOperation& Operation);

	/** The state a state drag carries. The stock view drags its current selection, so that is read from the view model. */
	UStateTreeState* GetDraggedState(const FDragDropOperation& Operation, const FStateTreeViewModel& ViewModel);

	/** An OUT transition track being dragged to reorder it. */
	class FTransitionDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FTransitionDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FTransitionDragDropOp> New(UStateTreeState& InOwnerState, const FGuid& InTransitionID, const FText& InLabel);

		TWeakObjectPtr<UStateTreeState> OwnerState;
		FGuid TransitionID;
	};

	/** A condition, task or modifier row being dragged to reorder it, or a task being dragged to another phase box. */
	class FNodeDragDropOp : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FNodeDragDropOp, FDecoratedDragDropOp)

		static TSharedRef<FNodeDragDropOp> New(UStateTreeState& InOwnerState, const FGuid& InNodeID, const FText& InLabel);

		TWeakObjectPtr<UStateTreeState> OwnerState;
		FGuid NodeID;

		/** The row's text, for the toast after a reorder. */
		FText Label;

		/** An ENodeRowKind; rows only accept drops of their own kind. */
		uint8 Kind = 0;

		/** Modifiers have no ID, so they are identified by their place in the animation task's list. */
		int32 ModifierIndex = INDEX_NONE;

		bool bCanChangePhase = false;
	};
}
