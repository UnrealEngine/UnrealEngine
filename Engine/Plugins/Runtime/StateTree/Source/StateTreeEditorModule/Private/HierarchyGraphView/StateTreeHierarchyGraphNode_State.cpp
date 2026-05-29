// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyGraphView/StateTreeHierarchyGraphNode_State.h"
#include "HierarchyGraphView/StateTreeHierarchyGraph.h"
#include "HierarchyGraphView/SStateTreeHierarchyGraphNode_State.h"
#include "HierarchyGraphView/StateTreeHierarchyGraphSchema.h"
#include "EdGraph/EdGraphPin.h"
#include "StateTreeState.h"
#include "StateTreeViewModel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeHierarchyGraphNode_State)

#define LOCTEXT_NAMESPACE "StateTreeHierarchyGraphNodeState"

namespace UE::StateTree::Editor::GraphView
{
	UHierarchyGraphNode_State::UHierarchyGraphNode_State()
	{
		bCanRenameNode = false;
	}

	FText UHierarchyGraphNode_State::GetNodeTitle(ENodeTitleType::Type TitleType) const
	{
		const UStateTreeState* State = GetOuterUHierarchyGraph()->GetState(StateID);
		return State ? FText::FromName(State->Name) : LOCTEXT("InvalidState", "Invalid State");
	}

	void UHierarchyGraphNode_State::AllocateDefaultPins()
	{
		// Transition pins (transition capability of the state)
		CreatePin(EGPD_Input, PC_Transition, TEXT("Transition"));
		CreatePin(EGPD_Output, PC_Transition, TEXT("Transition"));
		CreatePin(EGPD_Input, PC_Link, TEXT("Link"));
		CreatePin(EGPD_Output, PC_Link, TEXT("Link"));
	}

	TArray<UHierarchyGraphNode_State*> UHierarchyGraphNode_State::GetChildGraphNodes() const
	{
		UHierarchyGraph* Graph = GetOuterUHierarchyGraph();
		const UStateTreeState* State = Graph->GetState(StateID);
		if (!State)
		{
			return TArray<UHierarchyGraphNode_State*>();
		}

		TArray<UHierarchyGraphNode_State*> Result;
		Result.Reserve(State->Children.Num());
		for (const UStateTreeState* ChildState : State->Children)
		{
			if (UHierarchyGraphNode_State* ChildNode = Graph->GetNode(ChildState->ID))
			{
				Result.Add(ChildNode);
			}
		}
		return Result;
	}

	int32 UHierarchyGraphNode_State::GetStateDepth() const
	{
		UHierarchyGraph* Graph = GetOuterUHierarchyGraph();
		if (!ParentStateID.IsValid())
		{
			return 0;
		}

		int32 Depth = 0;
		const UStateTreeState* State = Graph->GetState(ParentStateID);
		while (State)
		{
			++Depth;
			State = State->Parent;
		}
		return Depth;
	}

	FText UHierarchyGraphNode_State::GetStateDescription() const
	{
		UHierarchyGraph* Graph = GetOuterUHierarchyGraph();
		const UStateTreeState* State = Graph->GetState(StateID);
		return State ? FText::FromString(State->Description) : FText::GetEmpty();
	}

	FLinearColor UHierarchyGraphNode_State::GetStateColor() const
	{
		UHierarchyGraph* Graph = GetOuterUHierarchyGraph();
		const UStateTreeState* State = Graph->GetState(StateID);
		return State ? Graph->GetViewModel()->GetStateColor(State) : FLinearColor();
	}

	bool UHierarchyGraphNode_State::HasChildren() const
	{
		UHierarchyGraph* Graph = GetOuterUHierarchyGraph();
		const UStateTreeState* State = Graph->GetState(StateID);
		return State && !State->Children.IsEmpty();
	}

	TSharedPtr<SGraphNode> UHierarchyGraphNode_State::CreateVisualWidget()
	{
		return SNew(SHierarchyGraphNode_State, this);
	}
}

#undef LOCTEXT_NAMESPACE
