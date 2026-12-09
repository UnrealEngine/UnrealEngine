// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFSandboxStateTreeUXDragDrop.h"

#include "StateTree.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"

namespace UE::UAF::StateTreeUX
{
namespace Private
{
	// FStateTreeSelectedDragDrop is private to the State Tree editor; its type ID is all IsOfType needs
	struct FStockStateTreeDragDropTypeId
	{
		static const FString& GetTypeId()
		{
			static const FString TypeId(TEXT("FActionTreeViewDragDrop"));
			return TypeId;
		}
	};
}

bool IsStateDrag(const FDragDropOperation& Operation)
{
	return Operation.IsOfType<FStateDragDropOp>() || Operation.IsOfType<Private::FStockStateTreeDragDropTypeId>();
}

UStateTreeState* GetDraggedState(const FDragDropOperation& Operation, const FStateTreeViewModel& ViewModel)
{
	UStateTreeState* State = nullptr;
	if (Operation.IsOfType<FStateDragDropOp>())
	{
		State = static_cast<const FStateDragDropOp&>(Operation).State.Get();
	}
	else if (Operation.IsOfType<Private::FStockStateTreeDragDropTypeId>())
	{
		State = ViewModel.GetLastSelectedState();
	}
	// A pill dragged from another open State Tree must not become a target, owner or child in this one
	return State && State->GetTypedOuter<UStateTree>() == ViewModel.GetStateTree() ? State : nullptr;
}

TSharedRef<FStateDragDropOp> FStateDragDropOp::New(UStateTreeState& InState)
{
	TSharedRef<FStateDragDropOp> Operation = MakeShared<FStateDragDropOp>();
	Operation->State = &InState;
	Operation->DefaultHoverText = FText::FromName(InState.Name);
	Operation->CurrentHoverText = Operation->DefaultHoverText;
	Operation->Construct();
	return Operation;
}

TSharedRef<FTransitionDragDropOp> FTransitionDragDropOp::New(UStateTreeState& InOwnerState, const FGuid& InTransitionID, const FText& InLabel)
{
	TSharedRef<FTransitionDragDropOp> Operation = MakeShared<FTransitionDragDropOp>();
	Operation->OwnerState = &InOwnerState;
	Operation->TransitionID = InTransitionID;
	Operation->DefaultHoverText = InLabel;
	Operation->CurrentHoverText = InLabel;
	Operation->Construct();
	return Operation;
}

TSharedRef<FNodeDragDropOp> FNodeDragDropOp::New(UStateTreeState& InOwnerState, const FGuid& InNodeID, const FText& InLabel)
{
	TSharedRef<FNodeDragDropOp> Operation = MakeShared<FNodeDragDropOp>();
	Operation->OwnerState = &InOwnerState;
	Operation->NodeID = InNodeID;
	Operation->Label = InLabel;
	Operation->DefaultHoverText = InLabel;
	Operation->CurrentHoverText = InLabel;
	Operation->Construct();
	return Operation;
}
}
