// Copyright Epic Games, Inc. All Rights Reserved.

#include "Debugger/StateTreeDebug.h"
#include "Debugger/StateTreeRuntimeValidationInstanceData.h"
#include "StateTreeExecutionContext.h"
#include "StateTreeInstanceData.h"

#if WITH_STATETREE_DEBUG

namespace UE::StateTree::Debug
{

FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnNodeEnterState_AnyThread;
FStateTreeDebug::FNodeDelegate FStateTreeDebug::OnNodeExitState_AnyThread;

FStateTreeDebug::FNodeReference::FNodeReference(gsl::not_null<const UStateTree*> InStateTree, FStateTreeIndex16 InNodeIndex)
	: StateTree(InStateTree)
	, Index(InNodeIndex)
{
}

void FStateTreeDebug::NodeEnterState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	FStateTreeInstanceData* InstanceData = ExecutionContext.GetMutableInstanceData();
	FGuid NodeId = Node.StateTree->GetNodeIdFromIndex(Node.Index);
	if (ensure(NodeId.IsValid()))
	{
		if (FRuntimeValidationInstanceData* RuntimeValidation = InstanceData->GetRuntimeValidation().GetInstanceData())
		{
			RuntimeValidation->NodeEnterState(NodeId);
		}
		OnNodeEnterState_AnyThread.Broadcast(ExecutionContext, FNodeDelegateArgs{.Node = Node, .NodeId = NodeId});
	}
}

void FStateTreeDebug::NodeExitState(const FStateTreeExecutionContext& ExecutionContext, FNodeReference Node)
{
	FStateTreeInstanceData* InstanceData = ExecutionContext.GetMutableInstanceData();
	FGuid NodeId = Node.StateTree->GetNodeIdFromIndex(Node.Index);
	if (ensure(NodeId.IsValid()))
	{
		if (FRuntimeValidationInstanceData* RuntimeValidation = InstanceData->GetRuntimeValidation().GetInstanceData())
		{
			RuntimeValidation->NodeExitState(NodeId);
		}
		OnNodeExitState_AnyThread.Broadcast(ExecutionContext, FNodeDelegateArgs{.Node = Node, .NodeId = NodeId});
	}
}

}//namespace UE::StateTree::Debug

#endif // WITH_STATETREE_DEBUG
