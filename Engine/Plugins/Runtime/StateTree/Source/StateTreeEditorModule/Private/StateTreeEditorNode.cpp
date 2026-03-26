// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeEditorNode.h"

#include "StateTreeEditorModule.h"
#include "Blueprint/StateTreeConditionBlueprintBase.h"
#include "Blueprint/StateTreeConsiderationBlueprintBase.h"
#include "Blueprint/StateTreeEvaluatorBlueprintBase.h"
#include "Blueprint/StateTreeTaskBlueprintBase.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeEditorNode)

void FStateTreeEditorNode::InitializeAs(TNotNull<UObject*> InOuter, TNotNull<const UScriptStruct*> InNodeStruct)
{
	Reset();
	Node.InitializeAs(InNodeStruct);
	InitializeInstanceData(InOuter);
}

void FStateTreeEditorNode::InitializeInstanceData(TNotNull<UObject*> InOuter)
{
	ID = FGuid::NewGuid();
	const FStateTreeNodeBase& NodeBase = GetNode().Get<FStateTreeNodeBase>();
	if (const UScriptStruct* InstanceType = Cast<const UScriptStruct>(NodeBase.GetInstanceDataType()))
	{
		Instance.InitializeAs(InstanceType);
	}
	else if (const UClass* InstanceClass = Cast<const UClass>(NodeBase.GetInstanceDataType()))
	{
		InstanceObject = NewObject<UObject>(InOuter, InstanceClass);
	}
	if (const UScriptStruct* RuntimeType = Cast<const UScriptStruct>(NodeBase.GetExecutionRuntimeDataType()))
	{
		ExecutionRuntimeData.InitializeAs(RuntimeType);
	}
	else if (const UClass* RuntimeClass = Cast<const UClass>(NodeBase.GetExecutionRuntimeDataType()))
	{
		ExecutionRuntimeDataObject = NewObject<UObject>(InOuter, RuntimeClass);
	}
}

FName FStateTreeEditorNode::GetName() const
{
	const UScriptStruct* NodeType = Node.GetScriptStruct();
	if (!NodeType)
	{
		return FName();
	}

	if (const FStateTreeNodeBase* NodePtr = Node.GetPtr<FStateTreeNodeBase>())
	{
		if (NodePtr->Name.IsNone())
		{
			if (InstanceObject &&
					(NodeType->IsChildOf(TBaseStructure<FStateTreeBlueprintTaskWrapper>::Get())
					|| NodeType->IsChildOf(TBaseStructure<FStateTreeBlueprintEvaluatorWrapper>::Get())
					|| NodeType->IsChildOf(TBaseStructure<FStateTreeBlueprintConditionWrapper>::Get())
					|| NodeType->IsChildOf(TBaseStructure<FStateTreeBlueprintConsiderationWrapper>::Get())))
			{
				return FName(InstanceObject->GetClass()->GetDisplayNameText().ToString());
			}
			return FName(NodeType->GetDisplayNameText().ToString());
		}
		return NodePtr->Name;
	}
	
	return FName();
}
