// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFStateTreeEditorSchema.h"

#include "StateTree.h"
#include "StateTreeEditorData.h"
#include "StateTreeState.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFStateTreeEditorSchema)

namespace UE::UAF::StateTree::Private
{
	static void AddMissingExecutionRuntimeData(FStateTreeEditorNode& EditorNode, UObject& Outer)
	{
		const FStateTreeNodeBase* Node = EditorNode.Node.GetPtr<const FStateTreeNodeBase>();
		const UStruct* RuntimeDataType = Node ? Node->GetExecutionRuntimeDataType() : nullptr;
		if (RuntimeDataType == nullptr || EditorNode.GetExecutionRuntimeData().IsValid())
		{
			return;
		}

		if (const UScriptStruct* RuntimeDataStruct = Cast<UScriptStruct>(RuntimeDataType))
		{
			EditorNode.ExecutionRuntimeData.InitializeAs(RuntimeDataStruct);
		}
		else if (const UClass* RuntimeDataClass = Cast<UClass>(RuntimeDataType))
		{
			EditorNode.ExecutionRuntimeDataObject = NewObject<UObject>(&Outer, RuntimeDataClass, NAME_None, RF_Transactional);
		}
	}
}

void UUAFStateTreeEditorSchema::PreValidate(TNotNull<UStateTree*> StateTree)
{
	Super::PreValidate(StateTree);

	// The editor data's PostLoad adds missing execution runtime data too.
	// But async loading compiles the state tree in its PostLoad, before the PostLoad of its editor data, so the compile fails without this.
	UStateTreeEditorData* EditorData = Cast<UStateTreeEditorData>(StateTree->EditorData);
	if (EditorData == nullptr)
	{
		return;
	}

	using UE::UAF::StateTree::Private::AddMissingExecutionRuntimeData;
	EditorData->VisitHierarchy([](UStateTreeState& State, UStateTreeState* /*ParentState*/)
	{
		for (FStateTreeEditorNode& Node : State.EnterConditions)
		{
			AddMissingExecutionRuntimeData(Node, State);
		}

		for (FStateTreeEditorNode& Node : State.Considerations)
		{
			AddMissingExecutionRuntimeData(Node, State);
		}

		for (FStateTreeEditorNode& Node : State.Tasks)
		{
			AddMissingExecutionRuntimeData(Node, State);
		}

		AddMissingExecutionRuntimeData(State.SingleTask, State);

		for (FStateTreeTransition& Transition : State.Transitions)
		{
			for (FStateTreeEditorNode& Node : Transition.Conditions)
			{
				AddMissingExecutionRuntimeData(Node, State);
			}
		}

		return EStateTreeVisitor::Continue;
	});

	for (FStateTreeEditorNode& Node : EditorData->Evaluators)
	{
		AddMissingExecutionRuntimeData(Node, *EditorData);
	}

	for (FStateTreeEditorNode& Node : EditorData->GlobalTasks)
	{
		AddMissingExecutionRuntimeData(Node, *EditorData);
	}
}
